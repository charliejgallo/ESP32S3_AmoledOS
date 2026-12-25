/*
 * BASTION - the battle's HUD and what the player does on it (bs_view.h)
 *
 * The field is the whole screen: a thin bar on top (life, credits, the
 * wave, speed, pause), and five floating buttons at the foot, the three
 * powers and the one that calls the next wave with who comes in it.
 *
 * Choosing a pad opens a panel over the half of the screen the pad is not
 * in, so the finger's place and its reach stay in sight. On an empty pad
 * it has the towers to build there (a first tap shows one's reach and what
 * it does, a second builds it), in cells as big as the towers owned allow;
 * on a tower, its upgrade, its aim and its sale. A tap on the field away
 * from any pad closes it.
 *
 * The buttons of the frame are a list (bs_hud_layout); the touch reads
 * rows 24 to 410 only (a finger on the rim reads as the last of them), so
 * what is under that is words, or the lower half of a button.
 */
#include "bs_view.h"

#include "aos_i18n.h"

#include <stdio.h>
#include <string.h>

#define C_WHITE  0xFFFF
#define C_DIM    0x9CF3
#define C_GOLD   0xFEA0
#define C_RED    0xF9A6
#define C_GREEN  0x47E8
#define C_PANEL  0x0843
#define C_BTN    0x2149
#define C_BTN_OFF 0x10A3

static const char *const STRINGS[STR_N] = {
    [STR_WAVE] = N_("Oleada"),
    [STR_CALL] = N_("¡OLEADA!"),
    [STR_UPGRADE] = N_("Mejorar"),
    [STR_SELL] = N_("Vender"),
    [STR_MAX] = N_("Al máximo"),
    [STR_FIRST] = N_("Primero"),
    [STR_STRONG] = N_("Más fuerte"),
    [STR_WEAK] = N_("Más débil"),
    [STR_NEAR] = N_("Más cercano"),
    [STR_DMG] = N_("Daño"),
    [STR_RANGE] = N_("Alcance"),
    [STR_KILLS] = N_("Bajas"),
    [STR_LEFT] = N_("Quedan"),
    [STR_HINT_PAD] = N_("Tocá una plataforma para poner una torre"),
    [STR_HINT_BUILD] = N_("Tocala de nuevo para construirla"),
    [STR_HINT_AIM] = N_("Tocá dónde cae el rayo, o el botón otra vez: apunta solo"),
    [STR_HINT_WAVE] = N_("Entre oleadas podés construir, mejorar y vender con calma"),
    [STR_NO_CREDITS] = N_("No alcanzan los créditos"),
    [STR_BOSS] = N_("¡JEFE!"),
    [STR_JAMMED] = N_("Saboteada"),
    [STR_PER_WAVE] = N_("por oleada"),
    [STR_PER_SEC] = N_("por segundo"),
    [STR_LAST] = N_("ÚLTIMA OLEADA"),
    [STR_AIR] = N_("aire"),
    [STR_GROUND] = N_("tierra"),
    [STR_BOOST] = N_("amplificada"),
    [STR_FINAL] = N_("Oleada final"),
    [STR_MILE] = N_("¡%d OLEADAS!"),
    [STR_MILE_PAY] = N_("+%d núcleos  +%d créditos  +%d vidas"),
    [STR_HINT_PICK] = N_("Tocá una torre para ver qué hace y hasta dónde llega"),
    [STR_HINT_AIR] = N_("Voladores: no les llegan Cañón, Lanzallamas, Riel ni Mortero"),
};

static void put(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src ? src : "");
}

void bs_ui_init(bs_ui_t *ui)
{
    memset(ui, 0, sizeof *ui);
    ui->sel = ui->pick = ui->aim = -1;
    ui->speed = 1;
    ui->seen_wave = -1;
}

void bs_hud_strings(bs_ui_t *ui)
{
    for (int i = 0; i < STR_N; i++) put(ui->str[i], sizeof ui->str[i], _(STRINGS[i]));
    for (int i = 0; i < TW_N; i++) {
        put(ui->tw_name[i], sizeof ui->tw_name[i], _(BS_TOWER[i].name));
        put(ui->tw_desc[i], sizeof ui->tw_desc[i], _(BS_TOWER[i].desc));
    }
    for (int i = 0; i < AL_N; i++) put(ui->al_name[i], sizeof ui->al_name[i], _(BS_ALIEN[i].name));
    for (int i = 0; i < PW_N; i++) put(ui->pw_name[i], sizeof ui->pw_name[i], _(BS_POWER[i].name));
}

static void hint(bs_ui_t *ui, const char *s, float secs)
{
    put(ui->hint, sizeof ui->hint, s);
    ui->hint_t = secs;
}

/* ---- the buttons of the frame ------------------------------------------------------------ */

static void btn(bs_ui_t *ui, int x, int y, int w, int h, int act, int arg, bool enabled)
{
    if (ui->nbtn >= BS_MAX_BTN) return;
    bs_btn_t *b = &ui->btn[ui->nbtn++];
    b->x = (int16_t)x;
    b->y = (int16_t)y;
    b->w = (int16_t)w;
    b->h = (int16_t)h;
    b->act = (uint8_t)act;
    b->arg = (uint8_t)arg;
    b->enabled = enabled;
}

static bool aims(int type)
{
    return !BS_TOWER[type].spin || type == TW_TESLA || type == TW_DRONE;
}

#define TEXT_H 82               /* under the build grid: a name, two lines of what it does, a hint */

void bs_hud_layout(bs_ui_t *ui, const bs_game_t *g)
{
    ui->nbtn = 0;
    ui->panel_h = 0;
    bool playing = g->state == BS_BUILD || g->state == BS_WAVE;
    btn(ui, 262, 2, 44, 36, ACT_SPEED, 0, playing);
    btn(ui, 310, 2, 44, 36, ACT_PAUSE, 0, true);
    if (!playing) return;
    if (ui->sel >= g->w->npad) ui->sel = -1;
    if (ui->sel < 0) {
        for (int i = 0; i < PW_N; i++)
            btn(ui, 12 + i * 54, BS_BTN_Y, 50, 52, ACT_POWER, i, g->kit.power[i] && g->power_cd[i] <= 0);
        if (g->state == BS_BUILD) btn(ui, 180, BS_BTN_Y, 176, 52, ACT_WAVE, 0, true);
        return;
    }
    /* the panel, in the half the pad is not in */
    bool below = BS_SY(g->w->pad_y[ui->sel]) < 245;
    if (!g->tw[ui->sel].on) {
        int n = 0;
        for (int t = 0; t < TW_N; t++) n += g->kit.owned[t] != 0;
        ui->cols = n <= 5 ? 5 : n <= 10 ? 5 : 7;
        int rows = (n + ui->cols - 1) / ui->cols;
        ui->cell_w = 350 / ui->cols;
        ui->cell_h = ui->cols == 7 ? 62 : 70;
        ui->panel_h = 8 + rows * ui->cell_h + TEXT_H;
        ui->panel_y = below ? BS_H - ui->panel_h : BS_TOP_H + 2;
        n = 0;
        for (int t = 0; t < TW_N; t++) {
            if (!g->kit.owned[t]) continue;
            btn(ui, 9 + (n % ui->cols) * ui->cell_w + 1, ui->panel_y + 6 + (n / ui->cols) * ui->cell_h + 1, ui->cell_w - 3,
                ui->cell_h - 3, ACT_PICK, t, g->credits >= bs_game_cost(g, t, 0));
            n++;
        }
    } else {
        const bs_tower_t *t = &g->tw[ui->sel];
        bool can = t->tier < BS_TIERS - 1;
        ui->panel_h = 150;
        ui->panel_y = below ? BS_H - ui->panel_h : BS_TOP_H + 2;
        int y = ui->panel_y + 34;
        btn(ui, 10, y, 114, 62, ACT_UPGRADE, 0, can && g->credits >= bs_game_cost(g, t->type, t->tier + 1));
        btn(ui, 127, y, 114, 62, ACT_MODE, 0, aims(t->type));
        btn(ui, 244, y, 114, 62, ACT_SELL, 0, true);
    }
}

/* ---- what the buttons do ------------------------------------------------------------------- */

static bool auto_strike(bs_game_t *g)
{
    /* where they are thickest */
    int best = -1, most = 0;
    for (int i = 0; i < BS_MAX_ALIENS; i++) {
        const bs_alien_t *a = &g->al[i];
        if (!a->on || a->y > BS_TOP_Y) continue;
        int n = 0;
        for (int k = 0; k < BS_MAX_ALIENS; k++) {
            const bs_alien_t *o = &g->al[k];
            if (!o->on) continue;
            float dx = o->x - a->x, dy = o->y - a->y;
            if (dx * dx + dy * dy < 4.0f) n += BS_ALIEN[o->type].boss ? 12 : (o->type == AL_BRUTE || o->type == AL_CARRIER ? 4 : 1);
        }
        if (n > most) {
            most = n;
            best = i;
        }
    }
    if (best < 0) {
        bs_game_sound(g, SND_DENY);
        return false;
    }
    return bs_game_power(g, PW_STRIKE, g->al[best].x, g->al[best].y);
}

static void act(bs_ui_t *ui, bs_game_t *g, const bs_btn_t *b)
{
    if (!b->enabled && b->act != ACT_PICK) {
        bs_game_sound(g, SND_DENY);
        if (b->act == ACT_UPGRADE && ui->sel >= 0 && g->tw[ui->sel].tier < BS_TIERS - 1) hint(ui, ui->str[STR_NO_CREDITS], 2.0f);
        return;
    }
    switch (b->act) {
    case ACT_SPEED:
        ui->speed = ui->speed % 3 + 1;
        bs_game_sound(g, SND_TAP);
        break;
    case ACT_PAUSE:
        ui->want_pause = true;
        break;
    case ACT_WAVE:
        bs_game_call_wave(g);
        ui->sel = ui->pick = -1;
        ui->aim = -1;
        break;
    case ACT_POWER:
        if (b->arg == PW_STRIKE) {
            if (ui->aim == PW_STRIKE) {
                auto_strike(g);
                ui->aim = -1;
                ui->hint_t = 0;
            } else {
                ui->aim = PW_STRIKE;
                hint(ui, ui->str[STR_HINT_AIM], 6.0f);
                bs_game_sound(g, SND_TAP);
            }
        } else {
            bs_game_power(g, b->arg, 0, 0);
        }
        break;
    case ACT_PICK:
        if (ui->pick == b->arg) {
            if (bs_game_build(g, ui->sel, b->arg)) {
                ui->pick = -1;
                ui->sel = -1;
                ui->hint_t = 0;
            } else {
                hint(ui, ui->str[STR_NO_CREDITS], 2.0f);
            }
        } else {
            ui->pick = b->arg;
            bs_game_sound(g, SND_TAP);
        }
        break;
    case ACT_UPGRADE:
        bs_game_upgrade(g, ui->sel);
        break;
    case ACT_SELL:
        bs_game_sell(g, ui->sel);
        ui->sel = -1;
        break;
    case ACT_MODE:
        bs_game_mode(g, ui->sel);
        break;
    default: break;
    }
}

/* the pad a finger means: the nearest one, up to a finger's width away */
static int pad_at(const bs_game_t *g, int x, int y)
{
    int best = -1;
    float bd = 1.0f;
    for (int i = 0; i < g->w->npad; i++) {
        float dx = (float)(x - BS_SX(g->w->pad_x[i])) / 38.0f;
        /* a tower stands above its pad: the finger goes for the tower */
        float dy = (float)(y - (BS_SY(g->w->pad_y[i]) - (g->tw[i].on ? 14 : 0))) / (g->tw[i].on ? 42.0f : 34.0f);
        float d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* the button under the finger: the nearest one, with a little air round it */
static const bs_btn_t *btn_at(const bs_ui_t *ui, int x, int y)
{
    const bs_btn_t *best = NULL;
    int bd = 7;
    for (int i = 0; i < ui->nbtn; i++) {
        const bs_btn_t *b = &ui->btn[i];
        bool top = b->act == ACT_SPEED || b->act == ACT_PAUSE;
        int dx = x < b->x ? b->x - x : x >= b->x + b->w ? x - (b->x + b->w) + 1 : 0;
        int dy = y < b->y ? b->y - y : y >= b->y + b->h ? y - (b->y + b->h) + 1 : 0;
        if (top && dy && ui->panel_h && ui->panel_y < 100) continue;    /* the panel starts right under the bar */
        if (top && dy) dy = dy > 6 ? dy - 6 : 0;
        int d = dx > dy ? dx : dy;
        if (d < bd) {
            bd = d;
            best = b;
        }
    }
    return best;
}

void bs_hud_tap(bs_ui_t *ui, bs_game_t *g, int x, int y)
{
    bs_hud_layout(ui, g);
    const bs_btn_t *b = btn_at(ui, x, y);
    if (b) {
        bs_btn_t c = *b;
        act(ui, g, &c);
        return;
    }
    if (y < BS_TOP_H) return;
    if (ui->panel_h && y >= ui->panel_y && y < ui->panel_y + ui->panel_h) return;
    if (g->state != BS_BUILD && g->state != BS_WAVE) return;
    if (ui->aim >= 0) {
        bs_game_power(g, ui->aim, ((float)x - BS_X0) / BS_PX, (BS_Y0 - (float)y) / BS_ROW_Y);
        ui->aim = -1;
        ui->hint_t = 0;
        return;
    }
    int p = pad_at(g, x, y);
    if (p != ui->sel) bs_game_sound(g, SND_TAP);
    ui->sel = p;
    ui->pick = -1;
    if (p >= 0) ui->hint_t = 0;
}

/* ---- drawing ------------------------------------------------------------------------------- */

/* the ui sheet has every icon twice: at 36 px and, IC_N further on, at 24 */
static void icon(bs_gfx_t *gf, const bs_art_t *art, int ic, int cx, int cy, int alpha)
{
    bs_spr(gf, &art->ui, ic, cx, cy, 0, alpha, 0, 0);
}

static void icon_s(bs_gfx_t *gf, const bs_art_t *art, int ic, int cx, int cy, int alpha)
{
    bs_spr(gf, &art->ui, IC_N + ic, cx, cy, 0, alpha, 0, 0);
}

/* a line of text with its middle on row cy */
static int text(bs_gfx_t *gf, const bs_font_t *f, int x, int cy, const char *s, uint16_t c, int flags)
{
    return bs_text(gf, f, x, cy - f->line_h / 2, s, c, flags);
}

/* text in lines no wider than w, up to 'max' of them (the last one takes
 * no more than fits). Returns how many. */
static int wrapped(bs_gfx_t *gf, const bs_font_t *f, int x, int y, int w, int max, const char *s, uint16_t c, int flags)
{
    char ln[100];
    int n = 0;
    while (*s && n < max) {
        size_t cut = 0, len = 0;
        for (;;) {
            size_t e = len;
            while (s[e] == ' ') e++;
            while (s[e] && s[e] != ' ') e++;
            if (e == len || e >= sizeof ln) break;
            memcpy(ln, s, e);
            ln[e] = 0;
            if (cut && bs_text_width(f, ln) > w) break;
            cut = len = e;
        }
        if (!cut) break;
        memcpy(ln, s, cut);
        ln[cut] = 0;
        if (gf) bs_text(gf, f, x, y + n * f->line_h, ln, c, flags);
        n++;
        s += cut;
        while (*s == ' ') s++;
    }
    return n;
}

static void button(bs_gfx_t *gf, const bs_btn_t *b, uint16_t color, int alpha)
{
    bs_rect(gf, b->x, b->y, b->w, b->h, b->enabled ? color : C_BTN_OFF, alpha, 12);
}

static const bs_btn_t *find(const bs_ui_t *ui, int act_id, int arg)
{
    for (int i = 0; i < ui->nbtn; i++) {
        if (ui->btn[i].act == act_id && ui->btn[i].arg == arg) return &ui->btn[i];
    }
    return NULL;
}

static void top_bar(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g)
{
    char s[40];
    const bs_font_t *fs = &art->font[FONT_S], *fm = &art->font[FONT_M];
    bs_rect(gf, 0, 0, BS_W, BS_TOP_H, 0x0000, 165, 0);
    bs_rect(gf, 0, BS_TOP_H, BS_W, 1, bs_rgb(g->w->accent), 200, 0);
    icon_s(gf, art, IC_HEART, 27, 21, 255);
    snprintf(s, sizeof s, "%d", g->lives);
    text(gf, fm, 42, 21, s, g->lives * 4 <= g->max_lives ? C_RED : C_WHITE, 0);
    icon_s(gf, art, IC_COIN, 92, 21, 255);
    snprintf(s, sizeof s, "%d", g->credits);
    text(gf, fm, 107, 21, s, C_GOLD, 0);
    icon_s(gf, art, IC_WAVE, 178, 21, 255);
    int shown = g->wave + (g->state == BS_BUILD ? 0 : 1);
    if (shown > g->nwaves) shown = g->nwaves;
    /* without end, the wave against the next goal */
    if (g->mode == BS_MODE_ENDLESS && g->mile_step > 0)
        snprintf(s, sizeof s, "%d/%d", shown, (g->wave / g->mile_step + 1) * g->mile_step);
    else if (g->mode == BS_MODE_ENDLESS) snprintf(s, sizeof s, "%d", shown);
    else snprintf(s, sizeof s, "%d/%d", shown, g->nwaves);
    text(gf, bs_text_width(fm, s) > 64 ? fs : fm, 193, 21, s, C_WHITE, 0);
    const bs_btn_t *b = find(ui, ACT_SPEED, 0);
    if (b) {
        button(gf, b, ui->speed > 1 ? bs_rgb(g->w->accent) : C_BTN, 230);
        icon_s(gf, art, IC_SPEED1 + ui->speed - 1, b->x + b->w / 2, b->y + b->h / 2, 255);
    }
    b = find(ui, ACT_PAUSE, 0);
    if (b) {
        button(gf, b, C_BTN, 230);
        icon_s(gf, art, IC_PAUSE, b->x + b->w / 2, b->y + b->h / 2, 255);
    }
}

static void foot(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g)
{
    char s[120];
    const bs_font_t *fs = &art->font[FONT_S], *fm = &art->font[FONT_M];
    for (int i = 0; i < PW_N; i++) {
        const bs_btn_t *b = find(ui, ACT_POWER, i);
        if (!b) continue;
        bool owned = g->kit.power[i] != 0;
        uint16_t c = bs_rgb(BS_POWER[i].color);
        button(gf, b, ui->aim == i ? c : C_BTN, owned ? 225 : 150);
        int cx = b->x + b->w / 2;
        if (!owned) {
            icon_s(gf, art, IC_LOCK, cx, b->y + b->h / 2, 130);
        } else if (g->power_cd[i] > 0) {
            icon(gf, art, IC_STRIKE + i, cx, b->y + 23, 80);
            snprintf(s, sizeof s, "%d", (int)(g->power_cd[i] + 0.99f));
            text(gf, fm, cx, b->y + 23, s, C_WHITE, BS_F_CENTER | BS_F_SHADOW);
            /* the wait, as a bar that empties */
            int w = (int)((float)(b->w - 12) * g->power_cd[i] / BS_POWER[i].cooldown);
            if (w > b->w - 12) w = b->w - 12;
            if (w > 0) bs_rect(gf, b->x + 6, b->y + b->h - 8, w, 4, c, 255, 0);
        } else {
            icon(gf, art, IC_STRIKE + i, cx, b->y + 23, 255);
            bs_rect(gf, b->x + 6, b->y + b->h - 8, b->w - 12, 4, c, 255, 0);
        }
    }
    const bs_btn_t *b = find(ui, ACT_WAVE, 0);
    if (b) {
        uint16_t acc = bs_rgb(g->w->accent);
        int pulse = (int)(ui->t * 3.0f) & 1;
        bs_rect(gf, b->x, b->y, b->w, b->h, acc, 255, 14);
        bs_rect(gf, b->x + 2, b->y + 2, b->w - 4, b->h - 4, 0x0841, pulse ? 200 : 225, 12);
        bool last = g->mode != BS_MODE_ENDLESS && g->wave == g->nwaves - 1;
        icon_s(gf, art, IC_PLAY, b->x + 18, b->y + 14, 255);
        snprintf(s, sizeof s, "%s %d", ui->str[STR_WAVE], g->wave + 1);
        text(gf, fs, b->x + 34, b->y + 13, last ? ui->str[STR_FINAL] : s, last ? C_GOLD : C_WHITE, 0);
        /* who comes */
        int counts[AL_N];
        bs_game_preview(g, counts);
        int x = b->x + 6, shown = 0;
        for (int a = 0; a < AL_N && shown < 3; a++) {
            if (!counts[a]) continue;
            bs_spr(gf, &art->al_icon, a, x + 15, b->y + 35, 0, 255, 0, 0);
            snprintf(s, sizeof s, "%d", counts[a]);
            text(gf, fs, x + 31, b->y + 36, s, BS_ALIEN[a].boss ? C_RED : C_WHITE, 0);
            x += 56;
            shown++;
        }
    } else if (g->state == BS_WAVE) {
        int left = g->alive;
        for (int i = 0; i < g->nsp; i++) left += g->sp[i].left;
        snprintf(s, sizeof s, "%s: %d", ui->str[STR_LEFT], left);
        int w = bs_text_width(fm, s);
        bs_rect(gf, 356 - w - 24, 402, w + 24, 32, 0x0000, 150, 14);
        text(gf, fm, 344, 418, s, C_WHITE, BS_F_RIGHT);
    }
}

static void build_panel(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g)
{
    char s[40];
    const bs_font_t *fs = &art->font[FONT_S], *fm = &art->font[FONT_M];
    for (int i = 0; i < ui->nbtn; i++) {
        const bs_btn_t *b = &ui->btn[i];
        if (b->act != ACT_PICK) continue;
        int t = b->arg;
        bool sel = ui->pick == t;
        bs_rect(gf, b->x, b->y, b->w, b->h, sel ? bs_rgb(BS_TOWER[t].accent) : C_BTN, sel ? 255 : 235, 10);
        if (sel) bs_rect(gf, b->x + 2, b->y + 2, b->w - 4, b->h - 4, 0x18E5, 255, 8);
        bs_spr(gf, &art->tw_icon, t, b->x + b->w / 2, b->y + (b->h < 64 ? 22 : 25), 0, b->enabled ? 255 : 100, 0, 0);
        snprintf(s, sizeof s, "%d", bs_game_cost(g, t, 0));
        text(gf, fs, b->x + b->w / 2, b->y + b->h - 9, s, b->enabled ? C_GOLD : C_RED, BS_F_CENTER);
    }
    int y = ui->panel_y + ui->panel_h - TEXT_H;
    if (ui->pick < 0) {
        wrapped(gf, fs, BS_W / 2, y + 16, 310, 2, ui->str[STR_HINT_PICK], C_DIM, BS_F_CENTER);
        return;
    }
    text(gf, fm, BS_W / 2, y + 12, ui->tw_name[ui->pick], bs_rgb(BS_TOWER[ui->pick].accent), BS_F_CENTER);
    int n = wrapped(gf, fs, BS_W / 2, y + 23, 324, 2, ui->tw_desc[ui->pick], C_WHITE, BS_F_CENTER);
    bool can = g->credits >= bs_game_cost(g, ui->pick, 0);
    if (!can || g->built < 4) {
        const char *h = ui->str[can ? STR_HINT_BUILD : STR_NO_CREDITS];
        bs_text(gf, fs, BS_W / 2, y + 23 + n * fs->line_h, h, can ? C_DIM : C_RED, BS_F_CENTER);
    }
}

static void tower_panel(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g)
{
    char s[320];
    const bs_tower_t *t = &g->tw[ui->sel];
    const bs_tower_def_t *d = &BS_TOWER[t->type];
    const bs_font_t *fs = &art->font[FONT_S], *fm = &art->font[FONT_M];
    int y = ui->panel_y;
    int w = text(gf, fm, 16, y + 17, ui->tw_name[t->type], bs_rgb(d->accent), 0);
    for (int k = 0; k < BS_TIERS; k++) icon_s(gf, art, k <= t->tier ? IC_STAR : IC_STAR_OFF, 16 + w + 18 + k * 22, y + 17, 255);
    /* what it does now */
    float dmg = bs_game_dmg(g, t->type, t->tier) * t->boost, rng = bs_game_range(g, t->type, t->tier);
    if (t->type == TW_BANK) {
        snprintf(s, sizeof s, "+%d %s", (int)(bs_tier_dmg(TW_BANK, t->tier) + 0.5f), ui->str[STR_PER_WAVE]);
    } else if (t->type == TW_RADAR) {
        snprintf(s, sizeof s, "%s +%d%%   %s %d.%d", ui->str[STR_DMG], 20 + 10 * t->tier, ui->str[STR_RANGE], (int)rng,
                 (int)(rng * 10.0f) % 10);
    } else {
        snprintf(s, sizeof s, "%s %d   %s %d.%d   %s %d", ui->str[STR_DMG], (int)(dmg + 0.5f), ui->str[STR_RANGE], (int)rng,
                 (int)(rng * 10.0f) % 10, ui->str[STR_KILLS], t->kills);
    }
    text(gf, fs, BS_W / 2, y + 110, s, C_WHITE, BS_F_CENTER);
    snprintf(s, sizeof s, "%s%s%s", d->ground ? ui->str[STR_GROUND] : "", d->ground && d->air ? " + " : "",
             d->air ? ui->str[STR_AIR] : "");
    if (t->off_t > 0) text(gf, fs, BS_W / 2, y + 130, ui->str[STR_JAMMED], C_RED, BS_F_CENTER);
    else if (t->boost > 1.0f) text(gf, fs, BS_W / 2, y + 130, ui->str[STR_BOOST], C_GREEN, BS_F_CENTER);
    else text(gf, fs, BS_W / 2, y + 130, s, C_DIM, BS_F_CENTER);

    const bs_btn_t *b = find(ui, ACT_UPGRADE, 0);
    if (b) {
        bool max = t->tier >= BS_TIERS - 1;
        int cx = b->x + b->w / 2;
        button(gf, b, max ? C_BTN_OFF : 0x2E45, 255);
        if (max) {
            text(gf, fs, cx, b->y + b->h / 2, ui->str[STR_MAX], C_DIM, BS_F_CENTER);
        } else {
            text(gf, fs, cx, b->y + 16, ui->str[STR_UPGRADE], b->enabled ? C_WHITE : C_DIM, BS_F_CENTER);
            icon_s(gf, art, IC_UPGRADE, b->x + 30, b->y + 42, b->enabled ? 255 : 110);
            snprintf(s, sizeof s, "%d", bs_game_cost(g, t->type, t->tier + 1));
            text(gf, fm, b->x + 48, b->y + 42, s, b->enabled ? C_GOLD : C_RED, 0);
        }
    }
    b = find(ui, ACT_MODE, 0);
    if (b) {
        int cx = b->x + b->w / 2;
        button(gf, b, C_BTN, 255);
        icon_s(gf, art, IC_TARGET, cx, b->y + 19, b->enabled ? 255 : 60);
        text(gf, fs, cx, b->y + 45, b->enabled ? ui->str[STR_FIRST + t->mode] : "-", b->enabled ? C_WHITE : C_DIM, BS_F_CENTER);
    }
    b = find(ui, ACT_SELL, 0);
    if (b) {
        int cx = b->x + b->w / 2;
        button(gf, b, 0x6904, 255);
        text(gf, fs, cx, b->y + 16, ui->str[STR_SELL], C_WHITE, BS_F_CENTER);
        icon_s(gf, art, IC_SELL, b->x + 30, b->y + 42, 255);
        snprintf(s, sizeof s, "+%d", bs_game_sell_value(g, ui->sel));
        text(gf, fm, b->x + 48, b->y + 42, s, C_GOLD, 0);
    }
}

static bool fliers_next(const bs_game_t *g)
{
    for (int i = 0; i < g->nnext; i++) {
        if (BS_ALIEN[g->next[i].alien].fly) return true;
    }
    return false;
}

void bs_hud_draw(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g)
{
    const bs_font_t *fs = &art->font[FONT_S], *fm = &art->font[FONT_M], *fl = &art->font[FONT_L];
    bool playing = g->state == BS_BUILD || g->state == BS_WAVE;
    if (playing) {
        if (ui->sel < 0) {
            foot(gf, art, ui, g);
        } else if (ui->panel_h) {
            uint16_t acc = bs_rgb(g->w->accent);
            bs_rect(gf, 0, ui->panel_y, BS_W, ui->panel_h, C_PANEL, 236, 0);
            bs_rect(gf, 0, ui->panel_y > 100 ? ui->panel_y : ui->panel_y + ui->panel_h, BS_W, 2, acc, 255, 0);
            if (!g->tw[ui->sel].on) build_panel(gf, art, ui, g);
            else tower_panel(gf, art, ui, g);
        }
    }
    top_bar(gf, art, ui, g);
    /* a hint, under the bar (or under the panel, when that is there) */
    const char *line = NULL;
    uint16_t lc = C_WHITE;
    if (ui->hint_t > 0) {
        line = ui->hint;
    } else if (playing && g->state == BS_BUILD && ui->sel < 0) {
        if (g->built == 0) {
            line = ui->str[STR_HINT_PAD];
        } else if (fliers_next(g)) {
            /* the ones in the air go past half the towers: say so before */
            line = ui->str[STR_HINT_AIR];
            lc = C_GOLD;
        } else if (g->wave == 1 && g->sector == 0 && g->w->order == 1) {
            line = ui->str[STR_HINT_WAVE];
        }
    }
    if (line) {
        int n = wrapped(NULL, fs, 0, 0, 330, 3, line, 0, 0);
        int y = ui->panel_h && ui->panel_y < 100 ? ui->panel_y + ui->panel_h + 2 : BS_TOP_H + 1;
        bs_rect(gf, 0, y, BS_W, n * fs->line_h + 8, 0x0000, 180, 0);
        wrapped(gf, fs, BS_W / 2, y + 4, 330, 3, line, lc, BS_F_CENTER);
    }
    /* the wave's name across the field as it starts */
    if (ui->banner_t > 0 && g->state == BS_WAVE) {
        char s[120];
        bool boss = false;
        for (int i = 0; i < g->nsp; i++) boss |= BS_ALIEN[g->sp[i].alien].boss != 0;
        int a = ui->banner_t > 0.4f ? 255 : (int)(ui->banner_t * 637.0f);
        bs_rect(gf, 0, 140, BS_W, 52, 0x0000, a * 150 / 255, 0);
        if (boss) {
            text(gf, fl, BS_W / 2, 166, ui->str[STR_BOSS], C_RED, BS_F_CENTER | BS_F_SHADOW);
        } else if (g->mode != BS_MODE_ENDLESS && g->wave == g->nwaves - 1) {
            text(gf, fl, BS_W / 2, 166, ui->str[STR_LAST], C_GOLD, BS_F_CENTER | BS_F_SHADOW);
        } else {
            snprintf(s, sizeof s, "%s %d", ui->str[STR_WAVE], g->wave + 1);
            text(gf, fl, BS_W / 2, 166, s, C_WHITE, BS_F_CENTER | BS_F_SHADOW);
        }
    }
    /* a goal of the mode without end, reached */
    if (ui->mile_t > 0 && g->mode == BS_MODE_ENDLESS) {
        char s[200];
        int a = ui->mile_t > 0.5f ? 255 : (int)(ui->mile_t * 510.0f);
        bs_rect(gf, 0, 200, BS_W, 84, 0x0000, a * 170 / 255, 0);
        snprintf(s, sizeof s, ui->str[STR_MILE], g->miles * g->mile_step);
        text(gf, fl, BS_W / 2, 224, s, C_GOLD, BS_F_CENTER | BS_F_SHADOW);
        snprintf(s, sizeof s, ui->str[STR_MILE_PAY], g->mile_cores, g->mile_credits, g->mile_lives);
        text(gf, bs_text_width(fm, s) > 350 ? fs : fm, BS_W / 2, 262, s, C_WHITE, BS_F_CENTER | BS_F_SHADOW);
    }
}
