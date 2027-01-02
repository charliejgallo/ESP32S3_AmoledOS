/*
 * SDR - the spectrum: a curve and a waterfall from the OS's receiver
 * (aos_sdr.h), drawn straight into two canvases.
 *
 * The receiver takes the radio while it runs, so it is open only while this
 * page is up, not paused and on screen.
 */
#include "ui.h"

#include "aos_sdr.h"

#include <math.h>

/* Controls on top, so that the waterfall runs down to the edge of the glass. */
#define TOP_Y       28
#define TOP_H       46
#define SIDE_BTN_W  58
#define PLOT_Y      80
#define PLOT_H      158
#define AXIS_Y      (PLOT_Y + PLOT_H + 1)
#define WF_Y        256
#define WF_H        (SCR_H - WF_Y)
#define WF_LINE     2                   /* rows a frame takes in the waterfall */

#define BURSTS      6                   /* bursts per frame */
/* Always received at the full rate, and a narrower view is the middle of it.
 * The radio's lower rates only drop samples, with no filter before: what is
 * outside the view would fold into it, as signals that are not there. */
#define RATE        80
#define FREQ_MIN    2200
#define FREQ_MAX    2700
#define OV_LABELS   16

enum { OV_NONE, OV_WIFI, OV_BLE, OV_ZIGBEE, OV_COUNT };

typedef struct {
    int32_t mhz, span, filter, gain, agc, nfft, smooth, wf_peak, hold, range, palette, overlay;
} cfg_t;

typedef struct {
    const char *name;
    int mhz, span, filter, overlay;
} preset_t;

static const preset_t PRESETS[] = {
    { N_("Vista amplia"), 2442, 80, AOS_SDR_FILTER_WIDE, OV_WIFI },
    { "Wi-Fi 1",  2412, 40, AOS_SDR_FILTER_WIDE, OV_WIFI },
    { "Wi-Fi 6",  2437, 40, AOS_SDR_FILTER_WIDE, OV_WIFI },
    { "Wi-Fi 11", 2462, 40, AOS_SDR_FILTER_WIDE, OV_WIFI },
    { "BLE 37",   2402, 16, AOS_SDR_FILTER_WIDE, OV_BLE },
    { "BLE 38",   2426, 16, AOS_SDR_FILTER_WIDE, OV_BLE },
    { "BLE 39",   2480, 16, AOS_SDR_FILTER_WIDE, OV_BLE },
    { "Zigbee",   2442, 80, AOS_SDR_FILTER_WIDE, OV_ZIGBEE },
};
#define PRESETS_N ((int)(sizeof PRESETS / sizeof PRESETS[0]))

static const cfg_t DEFAULTS = {
    .mhz = 2442, .span = 80, .filter = AOS_SDR_FILTER_WIDE, .gain = 40, .agc = 0, .nfft = 512,
    .smooth = 1, .wf_peak = 1, .hold = 0, .range = 50, .palette = 0, .overlay = OV_WIFI,
};

static const float SMOOTH[] = { 0.0f, 0.5f, 0.8f, 0.95f };

static struct {
    cfg_t c;
    bool paused, hidden, open;
    lv_obj_t *head, *head_sub, *plot, *wf, *status, *peak, *marker, *pause_btn, *axis[3];
    lv_obj_t *ov[OV_LABELS];
    lv_obj_t *keypad_value;
    uint16_t *plot_px, *wf_px;          /* RGB565 in PSRAM */
    int16_t *avg, *pk;                  /* a frame, tenths of dB */
    float *ema, *hold, *col_pk;         /* per column, dB */
    aos_sdr_frame_t frame;
    bool reset_traces;
    float floor_db;                     /* followed, for the scale */
    int marker_x;                       /* -1 none */
    int entry;                          /* the keypad's number */
    uint16_t lut[256];
} S = { .marker_x = -1 };

/* -------------------------------------------------------------------------- */
/* Settings                                                                    */
/* -------------------------------------------------------------------------- */

static void load(void)
{
    cfg_t *c = &S.c;
    const cfg_t *d = &DEFAULTS;
    c->mhz = ui_pref("mhz", d->mhz);
    c->span = ui_pref("rate", d->span);
    c->filter = ui_pref("filter", d->filter);
    c->gain = ui_pref("gain", d->gain);
    c->agc = ui_pref("agc", d->agc);
    c->nfft = ui_pref("nfft", d->nfft);
    c->smooth = ui_pref("smooth", d->smooth);
    c->wf_peak = ui_pref("wfpeak", d->wf_peak);
    c->hold = ui_pref("hold", d->hold);
    c->range = ui_pref("range", d->range);
    c->palette = ui_pref("pal", d->palette);
    c->overlay = ui_pref("overlay", d->overlay);
    /* A preference file edited by hand must not stop the receiver. */
    if (c->mhz < FREQ_MIN || c->mhz > FREQ_MAX) c->mhz = d->mhz;
    if (c->span != 80 && c->span != 40 && c->span != 16) c->span = d->span;
    if (c->nfft != 256 && c->nfft != 512 && c->nfft != 1024) c->nfft = d->nfft;
    if (c->filter < 0 || c->filter >= AOS_SDR_FILTER_COUNT) c->filter = d->filter;
    if (c->gain < 0 || c->gain > 80) c->gain = d->gain;
    if (c->smooth < 0 || c->smooth > 3) c->smooth = d->smooth;
    if (c->range < 30 || c->range > 90) c->range = d->range;
    if (c->palette < 0 || c->palette > 2) c->palette = d->palette;
    if (c->overlay < 0 || c->overlay >= OV_COUNT) c->overlay = d->overlay;
}

static void save(void)
{
    const cfg_t *c = &S.c;
    ui_pref_set("mhz", c->mhz);
    ui_pref_set("rate", c->span);
    ui_pref_set("filter", c->filter);
    ui_pref_set("gain", c->gain);
    ui_pref_set("agc", c->agc);
    ui_pref_set("nfft", c->nfft);
    ui_pref_set("smooth", c->smooth);
    ui_pref_set("wfpeak", c->wf_peak);
    ui_pref_set("hold", c->hold);
    ui_pref_set("range", c->range);
    ui_pref_set("pal", c->palette);
    ui_pref_set("overlay", c->overlay);
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                     */
/* -------------------------------------------------------------------------- */

static void palette_build(void)
{
    /* Stops of the three palettes, evenly spaced from quiet to loud. */
    static const uint32_t P[3][6] = {
        { 0x000000, 0x172A86, 0x0891B2, 0x22C55E, 0xFACC15, 0xEF4444 },
        { 0x000000, 0x333333, 0x666666, 0x999999, 0xCCCCCC, 0xFFFFFF },
        { 0x000000, 0x022C22, 0x065F46, 0x059669, 0x34D399, 0xECFDF5 },
    };
    for (int i = 0; i < 256; i++) {
        int seg = i * 5 / 256, t = i * 5 % 256;
        uint32_t a = P[S.c.palette][seg], b = P[S.c.palette][seg + 1];
        uint32_t rgb = 0;
        for (int s = 0; s < 24; s += 8) {
            int va = (a >> s) & 0xFF, vb = (b >> s) & 0xFF;
            rgb |= (uint32_t)(va + (vb - va) * t / 256) << s;
        }
        S.lut[i] = lv_color_to_u16(lv_color_hex(rgb));
    }
}

/* -------------------------------------------------------------------------- */
/* The receiver                                                                */
/* -------------------------------------------------------------------------- */

/* A part of the spectrum needs the finest one to have enough bins. */
static int nfft(void) { return S.c.span < RATE ? AOS_SDR_NFFT_MAX : S.c.nfft; }

static aos_sdr_config_t sdr_config(void)
{
    return (aos_sdr_config_t){
        .center_khz = (uint32_t)S.c.mhz * 1000u,
        .rate_msps = RATE,
        .filter = S.c.filter,
        .gain = S.c.agc ? -1 : S.c.gain,
        .nfft = nfft(),
        .avg = BURSTS,
    };
}

static void status(const char *text)
{
    if (!S.status) return;
    lv_label_set_text(S.status, text);
    if (text[0]) lv_obj_remove_flag(S.status, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.status, LV_OBJ_FLAG_HIDDEN);
}

static void receiver_stop(void)
{
    if (!S.open) return;
    S.open = false;
    aos_hal_sdr_close();
}

static void receiver_start(void)
{
    if (S.open || S.paused || S.hidden) return;
    if (!aos_hal_sdr_supported()) {
        status(_("Este firmware no incluye SDR"));
        return;
    }
    aos_sdr_config_t c = sdr_config();
    aos_sdr_err_t err = aos_hal_sdr_open(&c);
    if (err != AOS_SDR_OK) {
        status(err == AOS_SDR_NO_MEMORY ? _("No hay memoria") : _("La radio está ocupada"));
        return;
    }
    S.open = true;
    S.frame.seq = 0;
    status(_("Wi-Fi y Bluetooth en pausa..."));
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

/* lroundf is not in the firmware's table */
static int iround(float v) { return (int)(v < 0 ? v - 0.5f : v + 0.5f); }

static float view_lo(void) { return S.c.mhz - S.c.span / 2.0f; }

static int x_of(float mhz) { return iround((mhz - view_lo()) * SCR_W / S.c.span); }

static void vline(uint16_t *px, int h, int x, int y0, int y1, uint16_t c)
{
    if (x < 0 || x >= SCR_W) return;
    if (y0 < 0) y0 = 0;
    if (y1 > h - 1) y1 = h - 1;
    for (int y = y0; y <= y1; y++) px[y * SCR_W + x] = c;
}

/* The channel marks of the chosen overlay: shaded lines on the plot and a
 * small number over each. */
static void overlay_draw(void)
{
    const uint16_t mark = lv_color_to_u16(lv_color_hex(0x3F3F46));
    int used = 0;
    float freq[OV_LABELS];
    char text[OV_LABELS][4];
    int n = 0;

    if (S.c.overlay == OV_WIFI) {
        for (int ch = 1; ch <= 13 && n < OV_LABELS; ch++) {
            if (S.c.span > 40 && ch != 1 && ch != 6 && ch != 11) continue;
            freq[n] = 2407 + 5 * ch;
            snprintf(text[n++], 4, "%d", ch);
        }
    } else if (S.c.overlay == OV_BLE) {
        static const int adv[3] = { 2402, 2426, 2480 };
        for (int i = 0; i < 3; i++) {
            freq[n] = adv[i];
            snprintf(text[n++], 4, "%d", 37 + i);
        }
    } else if (S.c.overlay == OV_ZIGBEE) {
        for (int ch = 11; ch <= 26 && n < OV_LABELS; ch++) {
            freq[n] = 2405 + 5 * (ch - 11);
            snprintf(text[n++], 4, "%d", ch);
        }
    }

    for (int i = 0; i < n; i++) {
        int x = x_of(freq[i]);
        if (x < 6 || x > SCR_W - 6) continue;
        for (int y = 14; y < PLOT_H; y += 4) vline(S.plot_px, PLOT_H, x, y, y + 1, mark);
        lv_obj_t *l = S.ov[used++];
        lv_label_set_text(l, text[i]);
        lv_obj_set_pos(l, x - 10, PLOT_Y);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = used; i < OV_LABELS; i++) lv_obj_add_flag(S.ov[i], LV_OBJ_FLAG_HIDDEN);
}

/* The loudest bin under each column, or the nearest when none falls in it: the
 * view is the middle span / RATE of the n bins. */
static void columns(const int16_t *bins, int n, float *out)
{
    const int all = SCR_W * RATE, first = SCR_W * (RATE - S.c.span) / 2;
    const int half = all / 2;               /* rounds: a bin is its centre */
    for (int x = 0; x < SCR_W; x++) {
        int a = ((first + x * S.c.span) * n + half) / all;
        int b = ((first + (x + 1) * S.c.span) * n + half) / all;
        if (b <= a) b = a + 1;
        int m = bins[a];
        for (int i = a + 1; i < b && i < n; i++) {
            if (bins[i] > m) m = bins[i];
        }
        out[x] = m / 10.0f;
    }
}

/* The noise floor: a low quantile of the curve, by a coarse histogram. */
static float quiet_level(const float *v)
{
    int hist[160] = { 0 };
    for (int x = 0; x < SCR_W; x++) {
        int i = (int)(v[x] + 160);
        hist[i < 0 ? 0 : i > 159 ? 159 : i]++;
    }
    int sum = 0;
    for (int i = 0; i < 160; i++) {
        sum += hist[i];
        if (sum >= SCR_W / 5) return i - 160;
    }
    return -100;
}

static void plot_paint(void);

/* A new frame: into the curves, and on top of the waterfall. */
static void draw(void)
{
    static float col[SCR_W];
    int n = S.frame.nbins;
    float a = SMOOTH[S.c.smooth];
    columns(S.avg, n, col);
    columns(S.pk, n, S.col_pk);
    for (int x = 0; x < SCR_W; x++) {
        S.ema[x] = S.reset_traces ? col[x] : S.ema[x] * a + col[x] * (1 - a);
        if (S.reset_traces || S.col_pk[x] > S.hold[x]) S.hold[x] = S.col_pk[x];
    }
    float q = quiet_level(S.ema);
    S.floor_db = S.reset_traces ? q : S.floor_db * 0.9f + q * 0.1f;
    S.reset_traces = false;

    /* The waterfall: everything moves down, the new frame on top. */
    memmove(S.wf_px + WF_LINE * SCR_W, S.wf_px, (size_t)SCR_W * (WF_H - WF_LINE) * sizeof(uint16_t));
    const float *row = S.c.wf_peak ? S.col_pk : col;
    /* Peaks sit some dB above the average: their floor is higher. */
    float wf_bottom = S.floor_db + (S.c.wf_peak ? 6 : -2);
    for (int x = 0; x < SCR_W; x++) {
        int v = (int)((row[x] - wf_bottom) * 255 / S.c.range);
        S.wf_px[x] = S.lut[v < 0 ? 0 : v > 255 ? 255 : v];
    }
    for (int i = 1; i < WF_LINE; i++) memcpy(S.wf_px + i * SCR_W, S.wf_px, SCR_W * sizeof(uint16_t));
    lv_obj_invalidate(S.wf);
    plot_paint();
}

/* The curves as they are, on the plot. With none yet, only the channel marks. */
static void plot_paint(void)
{
    float bottom = S.floor_db - 6, range = S.c.range;
    const uint16_t bg = 0, fill = lv_color_to_u16(lv_color_hex(0x0F3D38));
    const uint16_t line = lv_color_to_u16(lv_color_hex(0x5EEAD4));
    const uint16_t held = lv_color_to_u16(lv_color_hex(0xFACC15));
    const uint16_t mk = lv_color_to_u16(lv_color_hex(0xFFFFFF));

    memset(S.plot_px, bg, SCR_W * PLOT_H * sizeof(uint16_t));
    overlay_draw();
    lv_obj_invalidate(S.plot);
    if (S.reset_traces) {
        lv_label_set_text(S.peak, "");
        return;
    }
    int prev = -1, prev_held = -1;
    for (int x = 0; x < SCR_W; x++) {
        int y = (int)((1 - (S.ema[x] - bottom) / range) * (PLOT_H - 1));
        y = y < 0 ? 0 : y > PLOT_H - 1 ? PLOT_H - 1 : y;
        vline(S.plot_px, PLOT_H, x, y + 2, PLOT_H - 1, fill);
        /* Max hold: a line under the live trace; off the scale it runs along
         * the edge (the range setting brings it back in). */
        if (S.c.hold) {
            int yh = (int)((1 - (S.hold[x] - bottom) / range) * (PLOT_H - 1));
            yh = yh < 0 ? 0 : yh > PLOT_H - 1 ? PLOT_H - 1 : yh;
            int was = prev_held < 0 ? yh : prev_held;
            vline(S.plot_px, PLOT_H, x, was < yh ? was : yh, was < yh ? yh : was, held);
            prev_held = yh;
        }
        int from = prev < 0 ? y : prev;
        vline(S.plot_px, PLOT_H, x, from < y ? from : y, (from < y ? y : from) + 1, line);
        prev = y;
    }
    if (S.marker_x >= 0) vline(S.plot_px, PLOT_H, S.marker_x, 0, PLOT_H - 1, mk);

    /* The strongest column, and the marker's reading. */
    int best = 0;
    for (int x = 1; x < SCR_W; x++) {
        if (S.ema[x] > S.ema[best]) best = x;
    }
    char t[64];
    snprintf(t, sizeof t, "%s %.1f  %d dB", LV_SYMBOL_UP,
             (double)(view_lo() + (best + 0.5f) * S.c.span / SCR_W), iround(S.ema[best]));
    lv_label_set_text(S.peak, t);
    if (S.marker_x >= 0) {
        snprintf(t, sizeof t, "%.1f MHz  %d dB",
                 (double)(view_lo() + (S.marker_x + 0.5f) * S.c.span / SCR_W), iround(S.ema[S.marker_x]));
        lv_label_set_text(S.marker, t);
    }
}

static void header(void)
{
    char t[64];
    snprintf(t, sizeof t, "%d MHz", (int)S.c.mhz);
    lv_label_set_text(S.head, t);
    static const char *const FILT[] = { N_("abierto"), N_("normal"), N_("estrecho") };
    char gain[24];
    if (S.c.agc) snprintf(gain, sizeof gain, "AGC");
    else snprintf(gain, sizeof gain, "%s %d", _("gan."), (int)S.c.gain);
    bool ism = S.c.mhz >= 2400 && S.c.mhz <= 2483;
    snprintf(t, sizeof t, "%d MHz \xC2\xB7 %s \xC2\xB7 %s%s", (int)S.c.span, gain, _(FILT[S.c.filter]),
             ism ? "" : " \xC2\xB7 ?");
    lv_label_set_text(S.head_sub, t);
    int v[3] = { (int)view_lo(), (int)S.c.mhz, (int)view_lo() + (int)S.c.span };
    for (int i = 0; i < 3; i++) {
        snprintf(t, sizeof t, "%d", v[i]);
        lv_label_set_text(S.axis[i], t);
    }
}

enum { LOOKS, RECEIVER, MOVED };        /* what a setting changes, each more than the last */

/* A new setting. One of the receiver's starts the curves again; the rest only
 * paint what there is in another way. */
static void apply(int what)
{
    save();
    palette_build();
    header();
    if (what == MOVED) {
        S.marker_x = -1;
        lv_label_set_text(S.marker, "");
        memset(S.wf_px, 0, (size_t)SCR_W * WF_H * sizeof(uint16_t));
        lv_obj_invalidate(S.wf);
    }
    if (what != LOOKS) {
        S.reset_traces = true;
        aos_sdr_config_t c = sdr_config();
        if (S.open) aos_hal_sdr_config(&c);
    }
    plot_paint();
}

/* -------------------------------------------------------------------------- */
/* The tuning sheet: presets, steps and a keypad                               */
/* -------------------------------------------------------------------------- */

static void tune_to(int mhz)
{
    S.c.mhz = mhz < FREQ_MIN ? FREQ_MIN : mhz > FREQ_MAX ? FREQ_MAX : mhz;
    apply(MOVED);
}

static void preset_cb(lv_event_t *e)
{
    const preset_t *p = &PRESETS[(intptr_t)lv_event_get_user_data(e)];
    S.c.mhz = p->mhz;
    S.c.span = p->span;
    S.c.filter = p->filter;
    S.c.overlay = p->overlay;
    ui_sheet_close();
    apply(MOVED);
}

static void step_value(void)
{
    char t[24];
    snprintf(t, sizeof t, "%d MHz", S.entry ? S.entry : (int)S.c.mhz);
    lv_label_set_text(S.keypad_value, t);
}

static void step_cb(lv_event_t *e)
{
    S.entry = 0;
    tune_to(S.c.mhz + (int)(intptr_t)lv_event_get_user_data(e));
    step_value();
}

static void key_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k == 10) {                          /* erase */
        S.entry /= 10;
    } else if (k == 11) {                   /* OK */
        if (S.entry) tune_to(S.entry);
        S.entry = 0;
        ui_sheet_close();
        return;
    } else if (S.entry < 1000) {
        S.entry = S.entry * 10 + k;
    }
    step_value();
}

static void tune_sheet(lv_event_t *e)
{
    (void)e;
    S.entry = 0;
    lv_obj_t *s = ui_sheet_open(_("Sintonizar"));
    int y = 0;
    for (int i = 0; i < PRESETS_N; i++) {
        ui_button(s, SIDE + (i % 2) * 172, y + (i / 2) * 54, 168, 48, _(PRESETS[i].name), AOS_C_CARD2,
                  preset_cb, (void *)(intptr_t)i);
    }
    y += (PRESETS_N + 1) / 2 * 54 + 12;

    S.keypad_value = ui_label(s, "", aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(S.keypad_value, SCR_W);
    lv_obj_set_style_text_align(S.keypad_value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.keypad_value, 0, y);
    step_value();
    y += 42;

    static const int STEP[4] = { -10, -1, 1, 10 };
    for (int i = 0; i < 4; i++) {
        char t[8];
        snprintf(t, sizeof t, "%+d", STEP[i]);
        ui_button(s, SIDE + i * 86, y, 82, 48, t, AOS_C_CARD2, step_cb, (void *)(intptr_t)STEP[i]);
    }
    y += 62;

    static const char *const KEY[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", LV_SYMBOL_BACKSPACE, "0", "OK" };
    static const int VAL[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11 };
    for (int i = 0; i < 12; i++) {
        ui_button(s, SIDE + (i % 3) * 114, y + (i / 3) * 58, 110, 52, KEY[i],
                  i == 11 ? lv_color_hex(0x0F766E) : AOS_C_CARD, key_cb, (void *)(intptr_t)VAL[i]);
    }
}

/* -------------------------------------------------------------------------- */
/* The settings sheet: one row each, a tap takes the next value                */
/* -------------------------------------------------------------------------- */

enum { SET_RATE, SET_AGC, SET_GAIN_DOWN, SET_GAIN_UP, SET_FILTER, SET_NFFT, SET_SMOOTH, SET_WF, SET_HOLD,
       SET_RANGE, SET_PALETTE, SET_OVERLAY, SET_RESET, SET_COUNT };

static lv_obj_t *s_row[SET_COUNT];

static void rows_text(void)
{
    static const char *const FILT[] = { N_("abierto"), N_("normal"), N_("estrecho") };
    static const char *const SM[] = { N_("no"), N_("poco"), N_("medio"), N_("mucho") };
    static const char *const PAL[] = { N_("color"), N_("gris"), N_("verde") };
    static const char *const OV[] = { N_("ninguno"), "Wi-Fi", "BLE", "Zigbee" };
    char t[64];
#define ROW(id, ...) do { snprintf(t, sizeof t, __VA_ARGS__); ui_button_text(s_row[id], t); } while (0)
    ROW(SET_RATE, "%s: %d MHz", _("Ancho"), (int)S.c.span);
    ROW(SET_AGC, "AGC: %s", S.c.agc ? _("sí") : _("no"));
    ROW(SET_GAIN_DOWN, "%s -5", _("Ganancia"));
    ROW(SET_GAIN_UP, "%d  +5", (int)S.c.gain);
    ROW(SET_FILTER, "%s: %s", _("Filtro"), _(FILT[S.c.filter]));
    ROW(SET_NFFT, "FFT: %d", nfft());
    ROW(SET_SMOOTH, "%s: %s", _("Promedio"), _(SM[S.c.smooth]));
    ROW(SET_WF, "%s: %s", _("Cascada"), S.c.wf_peak ? _("picos") : _("promedio"));
    ROW(SET_HOLD, "%s: %s", _("Retener máximo"), S.c.hold ? _("sí") : _("no"));
    ROW(SET_RANGE, "%s: %d dB", _("Rango"), (int)S.c.range);
    ROW(SET_PALETTE, "%s: %s", _("Colores"), _(PAL[S.c.palette]));
    ROW(SET_OVERLAY, "%s: %s", _("Canales"), _(OV[S.c.overlay]));
    ROW(SET_RESET, "%s", _("Valores por defecto"));
#undef ROW
}

static void row_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    int what = LOOKS;
    switch (id) {
    case SET_RATE:    S.c.span = S.c.span == 80 ? 40 : S.c.span == 40 ? 16 : 80; what = MOVED; break;
    case SET_AGC:     S.c.agc = !S.c.agc; what = RECEIVER; break;
    case SET_GAIN_DOWN: S.c.gain = S.c.gain >= 5 ? S.c.gain - 5 : 0; S.c.agc = 0; what = RECEIVER; break;
    case SET_GAIN_UP:   S.c.gain = S.c.gain <= 75 ? S.c.gain + 5 : 80; S.c.agc = 0; what = RECEIVER; break;
    case SET_FILTER:  S.c.filter = (S.c.filter + 1) % AOS_SDR_FILTER_COUNT; what = RECEIVER; break;
    case SET_NFFT:
        if (S.c.span < RATE) return;            /* only the finest one will do */
        S.c.nfft = S.c.nfft >= 1024 ? 256 : S.c.nfft * 2;
        what = RECEIVER;
        break;
    case SET_SMOOTH:  S.c.smooth = (S.c.smooth + 1) % 4; break;
    case SET_WF:      S.c.wf_peak = !S.c.wf_peak; break;
    case SET_HOLD:    S.c.hold = !S.c.hold; memcpy(S.hold, S.col_pk, SCR_W * sizeof(float)); break;
    case SET_RANGE:   S.c.range = S.c.range >= 80 ? 30 : S.c.range + 10; break;
    case SET_PALETTE: S.c.palette = (S.c.palette + 1) % 3; break;
    case SET_OVERLAY: S.c.overlay = (S.c.overlay + 1) % OV_COUNT; break;
    case SET_RESET:   S.c = DEFAULTS; what = MOVED; break;
    default: break;
    }
    apply(what);
    rows_text();
}

static void settings_sheet(lv_event_t *e)
{
    (void)e;
    lv_obj_t *s = ui_sheet_open(_("Ajustes"));
    int y = 0;
    for (int i = 0; i < SET_COUNT; i++) {
        bool half = i == SET_GAIN_DOWN || i == SET_GAIN_UP;
        int x = i == SET_GAIN_UP ? SIDE + 172 : SIDE;
        s_row[i] = ui_button(s, x, y, half ? 168 : SCR_W - 2 * SIDE, 48, "", AOS_C_CARD2, row_cb,
                             (void *)(intptr_t)i);
        if (i != SET_GAIN_DOWN) y += 54;
        if (i == SET_RESET - 1) y += 12;        /* apart from the rest */
    }
    ui_button_color(s_row[SET_RESET], lv_color_hex(0x7F1D1D));
    rows_text();
}

/* -------------------------------------------------------------------------- */
/* The page                                                                    */
/* -------------------------------------------------------------------------- */

static void pause_toggle(void)
{
    S.paused = !S.paused;
    ui_button_text(S.pause_btn, S.paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    if (S.paused) {
        receiver_stop();
        status(_("En pausa"));
    } else {
        S.reset_traces = true;
        receiver_start();
    }
}

static void pause_cb(lv_event_t *e) { (void)e; pause_toggle(); }

/* A tap on the curve or the waterfall puts the marker there; on it, takes it away. */
static void tap_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int x = p.x < 0 ? 0 : p.x > SCR_W - 1 ? SCR_W - 1 : p.x;
    if (S.marker_x >= 0 && abs(x - S.marker_x) < 10) {
        S.marker_x = -1;
        lv_label_set_text(S.marker, "");
    } else {
        S.marker_x = x;
    }
    plot_paint();
}

static lv_obj_t *canvas(lv_obj_t *page, int y, int h, uint16_t *px)
{
    lv_obj_t *c = lv_canvas_create(page);
    lv_canvas_set_buffer(c, px, SCR_W, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c, 0, y);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c, tap_cb, LV_EVENT_CLICKED, NULL);
    return c;
}

static bool alloc(void)
{
    S.plot_px = ui_psram(SCR_W * PLOT_H * sizeof(uint16_t));
    S.wf_px = ui_psram(SCR_W * WF_H * sizeof(uint16_t));
    S.avg = ui_psram(AOS_SDR_NFFT_MAX * sizeof(int16_t));
    S.pk = ui_psram(AOS_SDR_NFFT_MAX * sizeof(int16_t));
    S.ema = ui_psram(3 * SCR_W * sizeof(float));
    if (S.ema) {
        S.hold = S.ema + SCR_W;
        S.col_pk = S.hold + SCR_W;
    }
    return S.plot_px && S.wf_px && S.avg && S.pk && S.ema;
}

static void release(void)
{
    /* The page goes a moment later: its canvases must not outlive their pixels. */
    if (S.plot && lv_obj_is_valid(S.plot)) lv_obj_delete(S.plot);
    if (S.wf && lv_obj_is_valid(S.wf)) lv_obj_delete(S.wf);
    free(S.plot_px);
    free(S.wf_px);
    free(S.avg);
    free(S.pk);
    free(S.ema);
    S.plot_px = S.wf_px = NULL;
    S.avg = S.pk = NULL;
    S.ema = S.hold = S.col_pk = NULL;
    S.plot = S.wf = S.status = S.peak = S.marker = S.head = S.head_sub = S.pause_btn = NULL;
}

void spec_build(lv_obj_t *page)
{
    load();
    S.paused = S.hidden = false;
    S.marker_x = -1;
    S.reset_traces = true;
    if (!S.plot_px && !alloc()) {
        release();
        lv_obj_center(ui_label(page, _("No hay memoria"), aos_font_body, AOS_C_DIM));
        return;
    }
    memset(S.wf_px, 0, (size_t)SCR_W * WF_H * sizeof(uint16_t));
    memset(S.plot_px, 0, (size_t)SCR_W * PLOT_H * sizeof(uint16_t));
    palette_build();

    /* The frequency is the way into tuning: drawn as something to press. */
    lv_obj_t *head = ui_box(page, SIDE + SIDE_BTN_W + 14, ROW_TOP, SCR_W - 2 * (SIDE + SIDE_BTN_W + 14), 52);
    lv_obj_set_style_radius(head, 14, 0);
    lv_obj_set_style_bg_color(head, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(head, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_add_flag(head, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(head, tune_sheet, LV_EVENT_CLICKED, NULL);
    S.head = ui_label(head, "", aos_font_title, AOS_C_TEXT);
    lv_obj_align(S.head, LV_ALIGN_TOP_MID, 0, 0);
    S.head_sub = ui_label(head, "", &aos_montserrat_14, AOS_C_DIM);
    lv_obj_align(S.head_sub, LV_ALIGN_BOTTOM_MID, 0, -1);

    S.plot = canvas(page, PLOT_Y, PLOT_H, S.plot_px);
    S.wf = canvas(page, WF_Y, WF_H, S.wf_px);

    for (int i = 0; i < OV_LABELS; i++) {
        S.ov[i] = ui_label(page, "", &aos_montserrat_14, AOS_C_DIM);
        lv_obj_set_width(S.ov[i], 20);
        lv_obj_set_style_text_align(S.ov[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(S.ov[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 3; i++) {
        S.axis[i] = ui_label(page, "", &aos_montserrat_14, AOS_C_DIM);
        lv_obj_set_width(S.axis[i], 60);
        lv_obj_set_style_text_align(S.axis[i], i == 0 ? LV_TEXT_ALIGN_LEFT : i == 1 ? LV_TEXT_ALIGN_CENTER
                                                                                  : LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(S.axis[i], i == 0 ? 4 : i == 1 ? SCR_W / 2 - 30 : SCR_W - 64, AXIS_Y);
    }
    S.peak = ui_label(page, "", &aos_montserrat_14, lv_color_hex(0x5EEAD4));
    lv_obj_set_pos(S.peak, 6, PLOT_Y + 16);
    S.marker = ui_label(page, "", &aos_montserrat_14, AOS_C_TEXT);
    lv_obj_set_width(S.marker, 170);
    lv_obj_set_style_text_align(S.marker, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(S.marker, SCR_W - 176, PLOT_Y + 16);

    S.status = ui_label(page, "", aos_font_small, AOS_C_TEXT);
    lv_obj_set_width(S.status, SCR_W - 40);
    lv_label_set_long_mode(S.status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(S.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.status, 20, WF_Y + 50);
    status("");

    S.pause_btn = ui_button(page, SIDE + 4, TOP_Y, SIDE_BTN_W, TOP_H, LV_SYMBOL_PAUSE, lv_color_hex(0x0F766E),
                            pause_cb, NULL);
    ui_button(page, SCR_W - SIDE - 4 - SIDE_BTN_W, TOP_Y, SIDE_BTN_W, TOP_H, LV_SYMBOL_SETTINGS, AOS_C_CARD2,
              settings_sheet, NULL);

    header();
    receiver_start();
}

void spec_tick(void)
{
    if (!S.open || !S.plot) return;
    aos_sdr_err_t err;
    aos_sdr_state_t state = aos_hal_sdr_state(&err);
    if (state == AOS_SDR_FAILED) {
        receiver_stop();
        S.paused = true;
        ui_button_text(S.pause_btn, LV_SYMBOL_PLAY);
        status(err == AOS_SDR_BUSY ? _("La radio está ocupada")
               : err == AOS_SDR_NO_MEMORY ? _("No hay memoria") : _("La radio no entrega muestras"));
        return;
    }
    if (state != AOS_SDR_RUNNING) return;
    if (!aos_hal_sdr_read(&S.frame, S.avg, S.pk, AOS_SDR_NFFT_MAX)) return;
    /* Taken before the last change of a setting. */
    const aos_sdr_config_t *f = &S.frame.cfg, c = sdr_config();
    if (f->center_khz != c.center_khz || f->rate_msps != c.rate_msps || f->filter != c.filter ||
        f->gain != c.gain || f->nfft != c.nfft) return;
    status("");
    draw();
}

void spec_leave(void)
{
    receiver_stop();
    release();
}

void spec_hidden(bool hidden)
{
    S.hidden = hidden;
    if (hidden) receiver_stop();
    else receiver_start();
}
