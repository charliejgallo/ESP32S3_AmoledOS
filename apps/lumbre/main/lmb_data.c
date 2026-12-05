/*
 * LUMBRE - the tables: heroes, monsters, props, items, themes
 *
 * Every word here is N_() and goes through _() where it is shown.
 */
#include "lmb.h"

#include "aos_i18n.h"

#include <stdio.h>
#include <string.h>

const char *const lmb_theme_names[TH_N] = {
    N_("La Cripta"), N_("Las Cuevas de Hongos"), N_("Las Ruinas Inundadas"), N_("La Forja"),
};
const char *const lmb_theme_sets[TH_N] = { "t.crypt", "t.caves", "t.flooded", "t.forge" };
/* the light that is everywhere in a theme, before any flame: very little */
const uint32_t lmb_theme_ambient[TH_N] = { 0x10121E, 0x120F20, 0x0E161E, 0x160E0C };

const lmb_classdef_t lmb_classes[CL_N] = {
    [CL_GUARD] = {
        N_("Brena"), N_("la Guardiana"),
        N_("Placas, escudo y espada. Aguanta lo que otros no y devuelve los golpes."),
        "h.guard",
        { N_("Embestida"), N_("Baluarte") },
        { N_("Golpe de escudo a un vecino: lo empuja y lo deja aturdido."),
          N_("Cinco turnos: recibís la mitad del daño y devolvés cada golpe.") },
        { 0, 1 }, { 2, 3 }, 32, 5, 4, WP_SWORD, AR_MAIL, 0,
    },
    [CL_SHADE] = {
        N_("Iska"), N_("la Sombra"),
        N_("Dos cuchillos y una capucha. Pega el doble a quien no la vio venir."),
        "h.shade",
        { N_("Paso sombrío"), N_("Desvanecerse") },
        { N_("Salta a una casilla que ves, hasta cinco de distancia."),
          N_("Ocho turnos invisible; el primer golpe hace el triple.") },
        { 3, 2 }, { 2, 3 }, 24, 6, 4, WP_DAGGERS, AR_LEATHER, 0,
    },
    [CL_WITCH] = {
        N_("Ceniza"), N_("la Bruja"),
        N_("Un bastón con una brasa viva. Poca carne, mucho fuego."),
        "h.witch",
        { N_("Brasa"), N_("Escarcha") },
        { N_("Una brasa a un enemigo que ves: lo quema."),
          N_("Hiela a todos los que tenés cerca durante tres turnos.") },
        { 4, 5 }, { 1, 3 }, 21, 9, 5, WP_STAFF, AR_ROBE, 0xFFA868,
    },
    [CL_LAMP] = {
        N_("Tobías"), N_("el Farolero"),
        N_("Un farol en una pértiga: ve más lejos que nadie y espanta a los muertos."),
        "h.lamp",
        { N_("Fogonazo"), N_("Farol") },
        { N_("Un destello: aturde a los que ves cerca y quema a los muertos."),
          N_("Deja un farol encendido en el piso; ilumina y aleja a las ánimas.") },
        { 6, 7 }, { 3, 2 }, 26, 6, 7, WP_HAMMER, AR_LEATHER, 0xFFB050,
    },
};

#define TC (1 << TH_CRYPT)
#define TV (1 << TH_CAVES)
#define TF (1 << TH_FLOODED)
#define TG (1 << TH_FORGE)

const lmb_mondef_t lmb_mons[M_N] = {
    [M_RAT] = { N_("Rata gigante"), N_("Rápida y cobarde: huye cuando la lastimás y vuelve con otras."),
                "m.rat", 6, 1, 2, 0, 15, 65, 2, MF_FAST | MF_FLEE, TC | TV | TF, 1, 0, 0, 0 },
    [M_SKELETON] = { N_("Esqueleto"), N_("Se vuelve a armar si no lo rematás con fuego o luz."),
                     "m.skeleton", 12, 2, 4, 1, 10, 75, 4, MF_UNDEAD | MF_REVIVE, TC, 1, 0, 0x60FFC0, 0 },
    [M_WRAITH] = { N_("Ánima"), N_("Atraviesa paredes y roba brasa. Le teme a la luz fuerte."),
                   "m.wraith", 14, 2, 5, 0, 10, 80, 6, MF_UNDEAD | MF_PHASE | MF_SHY, TC | TF, 2, 1, 0x80E0FF, 0 },
    [M_BAT] = { N_("Murciélago"), N_("Vuela sin rumbo fijo y muy rápido."),
                "m.bat", 5, 1, 3, 0, 20, 65, 2, MF_FAST | MF_ERRATIC | MF_FLY, TC | TV, 1, 0, 0, 0 },
    [M_SPITCAP] = { N_("Escupehongo"), N_("No se mueve, pero escupe esporas venenosas de lejos."),
                    "m.spitcap", 16, 1, 2, 0, 10, 80, 5, MF_STILL | MF_RANGED, TV, 4, 0, 0x9060FF, 0 },
    [M_SLUG] = { N_("Babosa"), N_("Lenta y dura; su baba envenena."),
                 "m.slug", 22, 2, 4, 1, 6, 75, 5, MF_SLOW, TV | TF, 4, 0, 0, 0 },
    [M_BEETLE] = { N_("Escarabajo"), N_("Acorazado. Si quedás en línea, embiste."),
                   "m.beetle", 18, 3, 6, 3, 10, 75, 7, MF_CHARGE, TV | TG, 4, 0, 0, 0 },
    [M_DROWNED] = { N_("Ahogado"), N_("Lento y fuerte. En el agua se cura."),
                    "m.drowned", 26, 4, 7, 1, 7, 75, 8, MF_SLOW, TF, 7, 0, 0, 0 },
    [M_EEL] = { N_("Anguila"), N_("Vive en el agua honda y muerde a quien pasa por la orilla."),
                "m.eel", 16, 4, 6, 0, 12, 80, 7, MF_SWIM, TF, 7, 0, 0, 0 },
    [M_TOAD] = { N_("Sapo"), N_("Salta dos casillas y te trae con la lengua."),
                 "m.toad", 18, 3, 5, 0, 10, 75, 7, MF_LEAP, TF | TV, 6, 0, 0, 0 },
    [M_IMP] = { N_("Diablillo"), N_("Vuela, guarda distancia y tira fuego."),
                "m.imp", 14, 2, 4, 0, 12, 75, 8, MF_RANGED | MF_FLY | MF_SHY, TG, 10, 0, 0xFF8030, 0 },
    [M_AUTOMATON] = { N_("Autómata"), N_("Una guardia de bronce: lenta, blindada y brutal."),
                      "m.automaton", 40, 6, 10, 4, 6, 70, 14, MF_SLOW, TG, 10, 0, 0xFF9040, 0 },
    [M_SLAG] = { N_("Escoria"), N_("Cuando la golpeás fuerte se parte en dos."),
                 "m.slag", 30, 4, 7, 1, 8, 75, 10, MF_SPLIT, TG, 10, 0, 0xFF6020, 0 },
    [M_SLAGLING] = { N_("Escorita"), N_("Un pedazo de escoria, todavía caliente."),
                     "m.slagling", 10, 2, 4, 0, 10, 75, 3, 0, TG, 99, 0, 0xFF6020, 0 },
    [M_ABBESS] = { N_("La Abadesa de Hueso"), N_("Levanta a los muertos y dispara almas."),
                   "b.abbess", 70, 4, 7, 1, 10, 85, 40, MF_BOSS | MF_UNDEAD | MF_RANGED, TC, 3, 0, 0xFFB060, 1 },
    [M_MYCEL] = { N_("Madre Micelio"), N_("No se mueve: escupe esporas y pare bichos."),
                  "b.mycel", 100, 5, 8, 2, 10, 85, 60, MF_BOSS | MF_STILL | MF_RANGED, TV, 6, 0, 0x90FFC8, 1 },
    [M_KING] = { N_("El Rey Ahogado"), N_("Se hunde en el agua y sale al lado tuyo."),
                 "b.king", 120, 7, 11, 2, 9, 85, 80, MF_BOSS | MF_SWIM, TF, 9, 0, 0, 1 },
    [M_SMITH] = { N_("El Herrero de Ceniza"), N_("Su martillo prende fuego el piso."),
                  "b.smith", 160, 8, 13, 4, 8, 85, 120, MF_BOSS, TG, 12, 0, 0xFF7030, 1 },
};

const lmb_propdef_t lmb_props[P_N] = {
    [P_NONE] = { NULL, PK_DECAL, 0, 0, 0, 0, 0 },
    [P_TORCH] = { "p.torch", PK_WALL, 6, 6, 0xFF9A58, 112, 0 },
    [P_CANDLES] = { "p.candles", PK_FLOOR, 6, 4, 0xFFAE68, 78, 0 },
    [P_COFFIN] = { "p.coffin", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_BONES] = { "p.bones", PK_DECAL, 0, 0, 0, 0, 4 },
    [P_ALCOVE] = { "p.alcove", PK_WALL, 0, 0, 0, 0, 0 },
    [P_COBWEB] = { "p.cobweb", PK_WALL, 0, 0, 0, 0, 2 },
    [P_URN] = { "p.urn", PK_SOLID, 0, 0, 0, 0, 2 },
    [P_PILLAR] = { "p.pillar", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_SHROOMS] = { "p.shrooms", PK_FLOOR, 4, 4, 0x50E0E8, 70, 0 },
    [P_SHROOMS2] = { "p.shrooms2", PK_FLOOR, 4, 4, 0xB070FF, 70, 0 },
    [P_CRYSTALS] = { "p.crystals", PK_SOLID, 0, 4, 0x80B0FF, 80, 0 },
    [P_STALAG] = { "p.stalagmite", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_ROOTS] = { "p.roots", PK_WALL, 0, 0, 0, 0, 0 },
    [P_COLUMN] = { "p.column", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_STATUE] = { "p.statue", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_WEED] = { "p.weed", PK_WALL, 0, 0, 0, 0, 0 },
    [P_SHELLS] = { "p.shells", PK_DECAL, 0, 0, 0, 0, 0 },
    [P_ANVIL] = { "p.anvil", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_BRAZIER] = { "p.brazier", PK_SOLID, 6, 6, 0xFF8A3A, 150, 0 },
    [P_CHAINS] = { "p.chains", PK_WALL, 0, 0, 0, 0, 0 },
    [P_BARREL] = { "p.barrel", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_CRATE] = { "p.crate", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_CHEST] = { "p.chest", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_CHEST_OPEN] = { "p.chest", PK_SOLID, 0, 0, 0, 0, 0 },
    [P_LANTERN] = { "icons", PK_FLOOR, 0, 6, 0xFFC070, 140, 0 },
    [P_CAMPFIRE] = { "p.campfire", PK_FLOOR, 6, 7, 0xFF9040, 170, 0 },
};

/* ---- items ------------------------------------------------------------------ */

static const char *const PO_COLOR[PO_N] = {
    N_("Poción roja"), N_("Poción naranja"), N_("Poción celeste"),
    N_("Poción verde"), N_("Poción violeta"), N_("Poción blanca"),
};
static const char *const PO_NAME[PO_N] = {
    N_("Poción de curación"), N_("Poción de brasa"), N_("Poción de vigor"),
    N_("Poción de luz"), N_("Poción de veneno"), N_("Poción de llamarada"),
};
static const char *const PO_DESC[PO_N] = {
    N_("Cierra heridas y corta el veneno."), N_("Llena tu brasa."),
    N_("Te da más vida para siempre."), N_("Tu luz llega mucho más lejos por un rato."),
    N_("Mejor no tomarla."), N_("Estalla en llamas alrededor tuyo."),
};
static const char *const SC_SEAL[SC_N] = {
    N_("Pergamino de sello rojo"), N_("Pergamino de sello azul"), N_("Pergamino de sello verde"),
};
static const char *const SC_NAME[SC_N] = {
    N_("Pergamino del mapa"), N_("Pergamino del salto"), N_("Pergamino del sueño"),
};
static const char *const SC_DESC[SC_N] = {
    N_("Dibuja el piso entero en tu memoria."), N_("Te lleva a otro lugar del piso."),
    N_("Duerme a todos los enemigos que ves."),
};
static const char *const WP_NAME[WP_N] = {
    N_("Espada"), N_("Hacha"), N_("Maza"), N_("Dagas"), N_("Bastón"), N_("Martillo"),
};
static const char *const AR_NAME[AR_N] = {
    N_("Cuero"), N_("Cota de malla"), N_("Placas"), N_("Túnica rúnica"),
};
static const char *const RG_NAME[RG_N] = {
    N_("Anillo de vida"), N_("Anillo de brasa"), N_("Anillo de luz"), N_("Anillo de fuerza"),
};
static const char *const RG_DESC[RG_N] = {
    N_("Más vida mientras lo llevás."), N_("Más brasa y se recupera antes."),
    N_("Tu luz llega más lejos."), N_("Pegás más fuerte."),
};

const char *lmb_item_name(const lmb_game_t *g, const lmb_item_t *it, char *buf, int n)
{
    buf[0] = 0;
    switch (it->kind) {
    case IK_POTION: {
        int k = g->po_map[it->sub % PO_N];
        snprintf(buf, n, "%s", g->po_known[k] ? _(PO_NAME[k]) : _(PO_COLOR[it->sub % PO_N]));
        if (it->qty > 1) snprintf(buf + strlen(buf), n - strlen(buf), " x%d", it->qty);
        break;
    }
    case IK_SCROLL: {
        int k = g->sc_map[it->sub % SC_N];
        snprintf(buf, n, "%s", g->sc_known[k] ? _(SC_NAME[k]) : _(SC_SEAL[it->sub % SC_N]));
        if (it->qty > 1) snprintf(buf + strlen(buf), n - strlen(buf), " x%d", it->qty);
        break;
    }
    case IK_WEAPON:
        if (it->plus) snprintf(buf, n, "%s +%d", _(WP_NAME[it->sub % WP_N]), it->plus);
        else snprintf(buf, n, "%s", _(WP_NAME[it->sub % WP_N]));
        break;
    case IK_ARMOR:
        if (it->plus) snprintf(buf, n, "%s +%d", _(AR_NAME[it->sub % AR_N]), it->plus);
        else snprintf(buf, n, "%s", _(AR_NAME[it->sub % AR_N]));
        break;
    case IK_RING:
        snprintf(buf, n, "%s +%d", _(RG_NAME[it->sub % RG_N]), it->plus < 1 ? 1 : it->plus);
        break;
    case IK_GOLD:
        snprintf(buf, n, _("%d monedas"), it->qty);
        break;
    case IK_EMBER:
        snprintf(buf, n, "%s", _("Ascua"));
        break;
    }
    return buf;
}

static const uint8_t WP_DMG[WP_N][2] = { { 3, 6 }, { 2, 8 }, { 3, 5 }, { 2, 4 }, { 1, 4 }, { 3, 7 } };
static const uint8_t AR_DEF[AR_N] = { 1, 2, 3, 0 };

void lmb_weapon_dmg(const lmb_item_t *it, int *lo, int *hi)
{
    *lo = WP_DMG[it->sub % WP_N][0] + it->plus;
    *hi = WP_DMG[it->sub % WP_N][1] + it->plus;
}

int lmb_armor_def(const lmb_item_t *it)
{
    return AR_DEF[it->sub % AR_N] + it->plus;
}

const char *lmb_item_desc(const lmb_game_t *g, const lmb_item_t *it, char *buf, int n)
{
    buf[0] = 0;
    switch (it->kind) {
    case IK_POTION: {
        int k = g->po_map[it->sub % PO_N];
        snprintf(buf, n, "%s", g->po_known[k] ? _(PO_DESC[k]) : _("No sabés qué hace hasta tomarla."));
        break;
    }
    case IK_SCROLL: {
        int k = g->sc_map[it->sub % SC_N];
        snprintf(buf, n, "%s", g->sc_known[k] ? _(SC_DESC[k]) : _("No sabés qué dice hasta leerlo."));
        break;
    }
    case IK_WEAPON: {
        int lo, hi;
        lmb_weapon_dmg(it, &lo, &hi);
        const char *extra = "";
        if (it->sub == WP_MACE) extra = _(" A veces aturde.");
        if (it->sub == WP_DAGGERS) extra = _(" A veces pega dos veces.");
        if (it->sub == WP_STAFF) extra = _(" Da más brasa.");
        if (it->sub == WP_AXE) extra = _(" Golpes muy desparejos.");
        snprintf(buf, n, _("Daño %d-%d."), lo, hi);
        snprintf(buf + strlen(buf), n - strlen(buf), "%s", extra);
        break;
    }
    case IK_ARMOR:
        snprintf(buf, n, _("Defensa %d."), lmb_armor_def(it));
        if (it->sub == AR_ROBE) snprintf(buf + strlen(buf), n - strlen(buf), "%s", _(" Da más brasa."));
        break;
    case IK_RING:
        snprintf(buf, n, "%s", _(RG_DESC[it->sub % RG_N]));
        break;
    case IK_GOLD:
        snprintf(buf, n, "%s", _("Cuenta para el puntaje."));
        break;
    case IK_EMBER:
        snprintf(buf, n, "%s", _("Un pedazo de la Ascua. Se guarda aunque mueras: se gasta en el campamento."));
        break;
    }
    return buf;
}

int lmb_item_icon(const lmb_game_t *g, const lmb_item_t *it)
{
    (void)g;
    switch (it->kind) {
    case IK_POTION: return ICO_POTION + it->sub % PO_N;
    case IK_SCROLL: return ICO_SCROLL + it->sub % SC_N;
    case IK_WEAPON: return ICO_WEAPON + it->sub % WP_N;
    case IK_ARMOR: return ICO_ARMOR + it->sub % AR_N;
    case IK_RING: return ICO_RING + it->sub % RG_N;
    case IK_GOLD: return ICO_GOLD;
    case IK_EMBER: return ICO_EMBER;
    }
    return ICO_GOLD;
}
