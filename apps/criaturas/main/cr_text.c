/*
 * Criaturas - names and numbers.
 */
#include "cr_text.h"

#include <stdio.h>

#include "aos_i18n.h"
#include "cr_game.h"

static const char *const SPECIES[CR_N_SPECIES] = {
    N_("Fénix"), N_("Dragón"), N_("Kitsune"), N_("Grifo"), N_("Unicornio"),
    N_("Kraken"), N_("Hidra"), N_("Mantícora"), N_("Basilisco"), N_("Yeti"),
};

/* The element a species gives to another body: "%s de brasa" is the format
 * so that other languages can put it before ("Ember %s"). */
static const char *const ELEM_FMT[CR_N_SPECIES] = {
    N_("%s de brasa"), N_("%s de jade"), N_("%s de luna"), N_("%s de oro"),
    N_("%s de aurora"), N_("%s del abismo"), N_("%s de marea"), N_("%s de sombra"),
    N_("%s de ponzoña"), N_("%s de escarcha"),
};

static const char *const ELEM_ALONE[CR_N_SPECIES] = {
    N_("de brasa"), N_("de jade"), N_("de luna"), N_("de oro"), N_("de aurora"),
    N_("del abismo"), N_("de marea"), N_("de sombra"), N_("de ponzoña"), N_("de escarcha"),
};

const char *cr_species_name(int s)
{
    if (s < 0 || s >= CR_N_SPECIES) {
        return "?";
    }
    return _(SPECIES[s]);
}

void cr_beast_name(int body, int elem, char *out, size_t n)
{
    if (body == elem || elem < 0 || elem >= CR_N_SPECIES) {
        snprintf(out, n, "%s", cr_species_name(body));
    } else {
        snprintf(out, n, _(ELEM_FMT[elem]), cr_species_name(body));
    }
}

void cr_elem_name(int body, int elem, char *out, size_t n)
{
    if (body == elem || elem < 0 || elem >= CR_N_SPECIES) {
        out[0] = '\0';
    } else {
        snprintf(out, n, "%s", _(ELEM_ALONE[elem]));
    }
}

void cr_fmt_num(uint64_t v, char *out, size_t n)
{
    static const char *const SUF[] = { "k", "M", "B", "T" };
    if (v < 10000) {
        snprintf(out, n, "%u", (unsigned)v);
        return;
    }
    /* the decimal mark: "," in Spanish and German, "." in English */
    const char *dec = _(",");
    int i = -1;
    uint64_t whole = v, tenth = 0;
    while (whole >= 1000 && i < 3) {
        tenth = (whole % 1000) / 100;
        whole /= 1000;
        i++;
    }
    if (whole >= 100 || tenth == 0) {
        snprintf(out, n, "%u\xC2\xA0%s", (unsigned)whole, SUF[i]);
    } else {
        snprintf(out, n, "%u%s%u\xC2\xA0%s", (unsigned)whole, dec, (unsigned)tenth, SUF[i]);
    }
}

/* spaces to no-break spaces, so that "1 h" never splits across two lines */
static void nbsp(char *out, size_t n)
{
    char tmp[48];
    size_t j = 0;
    for (size_t i = 0; out[i] && j + 3 < sizeof tmp; i++) {
        if (out[i] == ' ') {
            tmp[j++] = (char)0xC2;
            tmp[j++] = (char)0xA0;
        } else {
            tmp[j++] = out[i];
        }
    }
    tmp[j] = '\0';
    snprintf(out, n, "%s", tmp);
}

static void fmt_dur(int32_t s, char *out, size_t n);

void cr_fmt_dur(int32_t s, char *out, size_t n)
{
    fmt_dur(s, out, n);
    nbsp(out, n);
}

static void fmt_dur(int32_t s, char *out, size_t n)
{
    if (s < 0) {
        s = 0;
    }
    if (s < 60) {
        snprintf(out, n, _("%d s"), (int)s);
    } else if (s < 3600) {
        snprintf(out, n, _("%d min"), (int)((s + 59) / 60));
    } else {
        int h = (int)(s / 3600), m = (int)((s % 3600) / 60);
        if (m) {
            snprintf(out, n, _("%d h %d min"), h, m);
        } else {
            snprintf(out, n, _("%d h"), h);
        }
    }
}

void cr_fmt_clock(int32_t s, char *out, size_t n)
{
    if (s < 0) {
        s = 0;
    }
    if (s >= 3600) {
        snprintf(out, n, "%d:%02d:%02d", (int)(s / 3600), (int)((s / 60) % 60), (int)(s % 60));
    } else {
        snprintf(out, n, "%d:%02d", (int)(s / 60), (int)(s % 60));
    }
}
