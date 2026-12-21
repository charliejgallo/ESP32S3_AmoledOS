/*
 * AmoledOS - the time as it is said in each language.
 *
 * A copy of the Hablada watchface's faces/face_hablada/main/hablada_phrase.h
 * (2026-12-21), for the firmware's own "say the time" (Settings >
 * Accessibility, aos_a11y.c): the two must say the same, so a change to the
 * rules goes to both, and faces/face_hablada/test/phrase_check.c tests them.
 *
 * Not a number read out digit by digit but the phrase a person says, with
 * each language's own rules. These are rules in code and not strings in a
 * catalogue: a translator can change "y cuarto", but not that German says
 * the half towards the next hour. Header-only and plain C (no LVGL, no HAL),
 * so faces/face_hablada/test/phrase_check.c runs it on the Mac for every
 * minute of the day.
 *
 * The shapes, with h the hour and m the minute:
 *
 *   es  "Son las diez en punto", "Es la una y cinco", "Son las diez y
 *       cuarto", "y media", from :35 the next hour "menos": "Son las ocho
 *       menos diez", "menos cuarto". La una in the singular; 0 and 12 are
 *       "las doce".
 *   en  "It's ten o'clock", "It's a quarter past ten", "It's half past ten",
 *       "It's a quarter to eleven", and the rest as a digital clock reads:
 *       "It's ten oh five", "It's ten twenty". "It's noon", "It's midnight"
 *       on the hour.
 *   de  "Es ist zehn Uhr", "fünf nach zehn", "Viertel nach zehn", "fünf vor
 *       halb elf", "halb elf" (the half is the NEXT hour's), "fünf nach halb
 *       elf", "zwanzig vor elf", "Viertel vor elf"; any other minute the same
 *       way ("drei nach zehn", "sieben vor halb elf", "eine Minute vor elf").
 *       "Es ist ein Uhr" but "halb eins"; "Es ist Mitternacht" at 0:00.
 *   fr  "Il est dix heures", "dix heures cinq", "dix heures et quart", "dix
 *       heures et demie", from :35 "onze heures moins vingt", "moins le
 *       quart". "une heure" in the singular; "midi" and "minuit" with "et
 *       demi" (no e); the minutes are feminine ("vingt et une").
 *   it  "Sono le dieci", "Sono le dieci e cinque", "e un quarto", "e mezza",
 *       from :40 "Sono le undici meno venti", "meno un quarto". "È l'una";
 *       "È mezzogiorno", "È mezzanotte".
 *
 * With the 12-hour clock the part of the day follows, from the hour it
 * really is (11:45 is "las doce menos cuarto de la mañana"): "de la
 * madrugada / mañana / del mediodía / de la tarde / de la noche", "in the
 * morning / afternoon / evening / at night", "nachts / morgens / vormittags
 * / mittags / nachmittags / abends", "du matin / de l'après-midi / du soir"
 * (none after midi and minuit), "di notte / di mattina / del pomeriggio / di
 * sera" (none after mezzogiorno and mezzanotte). Noon and midnight in
 * English take none either.
 *
 * The date, said after the time when asked: "Hoy es lunes veintiuno de
 * diciembre.", "Today is Monday, December twenty-first.", "Heute ist Montag,
 * der einundzwanzigste Dezember.", "Nous sommes le lundi vingt et un
 * décembre.", "Oggi è lunedì ventuno dicembre." And the date as the face
 * writes it, two lines: "Lunes" / "21 de diciembre" (and Portuguese, which
 * has no voice but is read).
 *
 * UTF-8 throughout: the voice takes UTF-8, and the written date stays in
 * Latin-1's letters, which the face's font has.
 */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { HP_ES, HP_EN, HP_DE, HP_FR, HP_IT, HP_PT, HP_NLANG };
#define HP_NVOICE   HP_PT       /* the languages with a phrase, and a voice */

/* "es", "en-US", "de"... -> HP_*, or -1 */
static inline int hp_lang(const char *code)
{
    static const char *const CODES[HP_NLANG] = { "es", "en", "de", "fr", "it", "pt" };
    if (!code) {
        return -1;
    }
    for (int i = 0; i < HP_NLANG; i++) {
        if (code[0] == CODES[i][0] && code[1] == CODES[i][1] &&
            (code[2] == '\0' || code[2] == '-' || code[2] == '_')) {
            return i;
        }
    }
    return -1;
}

static inline const char *hp_code(int lang)
{
    static const char *const CODES[HP_NLANG] = { "es", "en", "de", "fr", "it", "pt" };
    return lang >= 0 && lang < HP_NLANG ? CODES[lang] : "es";
}

/* ------------------------------------------------------------------ text -- */

typedef struct {
    char  *s;
    size_t n, len;
} hp_buf_t;

static inline void hp_put(hp_buf_t *b, const char *fmt, ...)
{
    if (b->len + 1 >= b->n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b->s + b->len, b->n - b->len, fmt, ap);
    va_end(ap);
    if (w > 0) {
        b->len += (size_t)w;
        if (b->len >= b->n) {
            b->len = b->n - 1;
        }
    }
}

/* -------------------------------------------------------------- numbers -- */

static const char *const HP_ES_N[30] = {
    "cero", "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve",
    "diez", "once", "doce", "trece", "catorce", "quince", "dieciséis", "diecisiete",
    "dieciocho", "diecinueve", "veinte", "veintiuno", "veintidós", "veintitrés",
    "veinticuatro", "veinticinco", "veintiséis", "veintisiete", "veintiocho", "veintinueve",
};

/* 0..59 */
static inline void hp_es_num(hp_buf_t *b, int n)
{
    static const char *const TENS[6] = { "", "", "", "treinta", "cuarenta", "cincuenta" };
    if (n < 30) {
        hp_put(b, "%s", HP_ES_N[n]);
    } else if (n % 10 == 0) {
        hp_put(b, "%s", TENS[n / 10]);
    } else {
        hp_put(b, "%s y %s", TENS[n / 10], HP_ES_N[n % 10]);
    }
}

static const char *const HP_EN_N[20] = {
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
    "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
    "seventeen", "eighteen", "nineteen",
};

static inline void hp_en_num(hp_buf_t *b, int n)
{
    static const char *const TENS[6] = { "", "", "twenty", "thirty", "forty", "fifty" };
    if (n < 20) {
        hp_put(b, "%s", HP_EN_N[n]);
    } else if (n % 10 == 0) {
        hp_put(b, "%s", TENS[n / 10]);
    } else {
        hp_put(b, "%s-%s", TENS[n / 10], HP_EN_N[n % 10]);
    }
}

/* 1..31: first, second, ... thirty-first */
static inline void hp_en_ord(hp_buf_t *b, int n)
{
    static const char *const ORD[20] = {
        "zeroth", "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
        "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth", "fourteenth",
        "fifteenth", "sixteenth", "seventeenth", "eighteenth", "nineteenth",
    };
    if (n < 20) {
        hp_put(b, "%s", ORD[n]);
    } else if (n == 20) {
        hp_put(b, "twentieth");
    } else if (n == 30) {
        hp_put(b, "thirtieth");
    } else {
        hp_put(b, "%s-%s", n < 30 ? "twenty" : "thirty", ORD[n % 10]);
    }
}

static const char *const HP_DE_N[20] = {
    "null", "eins", "zwei", "drei", "vier", "fünf", "sechs", "sieben", "acht", "neun",
    "zehn", "elf", "zwölf", "dreizehn", "vierzehn", "fünfzehn", "sechzehn", "siebzehn",
    "achtzehn", "neunzehn",
};

/* 1..39, the units first: "einundzwanzig" */
static inline void hp_de_num(hp_buf_t *b, int n)
{
    if (n < 20) {
        hp_put(b, "%s", HP_DE_N[n]);
        return;
    }
    const char *tens = n < 30 ? "zwanzig" : "dreißig";
    if (n % 10 == 0) {
        hp_put(b, "%s", tens);
    } else {
        hp_put(b, "%sund%s", n % 10 == 1 ? "ein" : HP_DE_N[n % 10], tens);
    }
}

/* 1..31: "erste", "dritte", "siebte", "achte", "zwanzigste" */
static inline void hp_de_ord(hp_buf_t *b, int n)
{
    if (n == 1) {
        hp_put(b, "erste");
    } else if (n == 3) {
        hp_put(b, "dritte");
    } else if (n == 7) {
        hp_put(b, "siebte");
    } else if (n == 8) {
        hp_put(b, "achte");
    } else {
        hp_de_num(b, n);
        hp_put(b, n < 20 ? "te" : "ste");
    }
}

static const char *const HP_FR_N[20] = {
    "zéro", "un", "deux", "trois", "quatre", "cinq", "six", "sept", "huit", "neuf",
    "dix", "onze", "douze", "treize", "quatorze", "quinze", "seize", "dix-sept",
    "dix-huit", "dix-neuf",
};

/* 1..59; fem gives "une" for the minutes ("vingt et une") */
static inline void hp_fr_num(hp_buf_t *b, int n, bool fem)
{
    static const char *const TENS[6] = { "", "", "vingt", "trente", "quarante", "cinquante" };
    const char *one = fem ? "une" : "un";
    if (n == 1) {
        hp_put(b, "%s", one);
    } else if (n < 20) {
        hp_put(b, "%s", HP_FR_N[n]);
    } else if (n % 10 == 0) {
        hp_put(b, "%s", TENS[n / 10]);
    } else if (n % 10 == 1) {
        hp_put(b, "%s et %s", TENS[n / 10], one);
    } else {
        hp_put(b, "%s-%s", TENS[n / 10], HP_FR_N[n % 10]);
    }
}

static const char *const HP_IT_N[20] = {
    "zero", "uno", "due", "tre", "quattro", "cinque", "sei", "sette", "otto", "nove",
    "dieci", "undici", "dodici", "tredici", "quattordici", "quindici", "sedici",
    "diciassette", "diciotto", "diciannove",
};

/* 1..59: "ventuno", "ventotto" (the tens lose their vowel), "ventitré" */
static inline void hp_it_num(hp_buf_t *b, int n)
{
    static const char *const TENS[6] = { "", "", "venti", "trenta", "quaranta", "cinquanta" };
    if (n < 20) {
        hp_put(b, "%s", HP_IT_N[n]);
        return;
    }
    const char *t = TENS[n / 10];
    int u = n % 10;
    if (u == 1 || u == 8) {
        hp_put(b, "%.*s%s", (int)strlen(t) - 1, t, HP_IT_N[u]);
    } else if (u == 3) {
        hp_put(b, "%stré", t);
    } else if (u == 0) {
        hp_put(b, "%s", t);
    } else {
        hp_put(b, "%s%s", t, HP_IT_N[u]);
    }
}

/* ---------------------------------------------------------------- names -- */

/* tm_wday: 0 = Sunday */
static const char *const HP_DAYS[HP_NLANG][7] = {
    { "domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado" },
    { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" },
    { "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag" },
    { "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" },
    { "domenica", "lunedì", "martedì", "mercoledì", "giovedì", "venerdì", "sabato" },
    { "domingo", "segunda-feira", "terça-feira", "quarta-feira", "quinta-feira", "sexta-feira", "sábado" },
};

/* tm_mon: 0 = January */
static const char *const HP_MONTHS[HP_NLANG][12] = {
    { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto",
      "septiembre", "octubre", "noviembre", "diciembre" },
    { "January", "February", "March", "April", "May", "June", "July", "August",
      "September", "October", "November", "December" },
    { "Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August",
      "September", "Oktober", "November", "Dezember" },
    { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août",
      "septembre", "octobre", "novembre", "décembre" },
    { "gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto",
      "settembre", "ottobre", "novembre", "dicembre" },
    { "janeiro", "fevereiro", "março", "abril", "maio", "junho", "julho", "agosto",
      "setembro", "outubro", "novembro", "dezembro" },
};

/* ------------------------------------------------------------- the time -- */

/* 1..12 for an hour of 0..23 */
static inline int hp_h12(int h)
{
    h %= 12;
    return h ? h : 12;
}

static void hp_es(hp_buf_t *b, int h, int m, bool h12)
{
    int sh = m < 35 ? h : (h + 1) % 24;         /* the hour that is said */
    int w = hp_h12(sh);
    if (w == 1) {
        hp_put(b, "Es la una");
    } else {
        hp_put(b, "Son las %s", HP_ES_N[w]);
    }
    if (m == 0) {
        hp_put(b, " en punto");
    } else if (m == 15) {
        hp_put(b, " y cuarto");
    } else if (m == 30) {
        hp_put(b, " y media");
    } else if (m == 45) {
        hp_put(b, " menos cuarto");
    } else if (m < 35) {
        hp_put(b, " y ");
        hp_es_num(b, m);
    } else {
        hp_put(b, " menos ");
        hp_es_num(b, 60 - m);
    }
    if (h12) {
        hp_put(b, "%s", h == 0 || h >= 21 ? " de la noche"
                      : h <= 5            ? " de la madrugada"
                      : h <= 11           ? " de la mañana"
                      : h == 12           ? " del mediodía"
                                          : " de la tarde");
    }
}

static void hp_en(hp_buf_t *b, int h, int m, bool h12)
{
    if (m == 0 && (h == 0 || h == 12)) {
        hp_put(b, "It's %s", h ? "noon" : "midnight");
        return;
    }
    if (m == 0) {
        hp_put(b, "It's %s o'clock", HP_EN_N[hp_h12(h)]);
    } else if (m == 15) {
        hp_put(b, "It's a quarter past %s", HP_EN_N[hp_h12(h)]);
    } else if (m == 30) {
        hp_put(b, "It's half past %s", HP_EN_N[hp_h12(h)]);
    } else if (m == 45) {
        hp_put(b, "It's a quarter to %s", HP_EN_N[hp_h12(h + 1)]);
    } else {
        hp_put(b, "It's %s %s", HP_EN_N[hp_h12(h)], m < 10 ? "oh " : "");
        hp_en_num(b, m);
    }
    if (h12) {
        hp_put(b, "%s", h >= 5 && h <= 11  ? " in the morning"
                      : h >= 12 && h <= 17 ? " in the afternoon"
                      : h >= 18 && h <= 21 ? " in the evening"
                                           : " at night");
    }
}

/* the hour after "nach", "vor", "halb": "eins" */
static inline const char *hp_de_hour(int h)
{
    return HP_DE_N[hp_h12(h)];
}

static void hp_de(hp_buf_t *b, int h, int m, bool h12)
{
    if (m == 0 && h == 0) {
        hp_put(b, "Es ist Mitternacht");
        return;
    }
    hp_put(b, "Es ist ");
    int next = h + 1;
    if (m == 0) {
        int w = hp_h12(h);
        hp_put(b, "%s Uhr", w == 1 ? "ein" : HP_DE_N[w]);
    } else if (m == 15) {
        hp_put(b, "Viertel nach %s", hp_de_hour(h));
    } else if (m == 45) {
        hp_put(b, "Viertel vor %s", hp_de_hour(next));
    } else if (m == 30) {
        hp_put(b, "halb %s", hp_de_hour(next));
    } else {
        /* the minutes counted from the nearest of :00, :30 and :60 */
        int n;
        const char *rel, *half = "";
        int hr = h;
        if (m <= 20) {
            n = m, rel = "nach";
        } else if (m < 30) {
            n = 30 - m, rel = "vor", half = "halb ", hr = next;
        } else if (m < 40) {
            n = m - 30, rel = "nach", half = "halb ", hr = next;
        } else {
            n = 60 - m, rel = "vor", hr = next;
        }
        if (n == 1) {
            hp_put(b, "eine Minute");
        } else {
            hp_de_num(b, n);
        }
        hp_put(b, " %s %s%s", rel, half, hp_de_hour(hr));
    }
    if (h12) {
        hp_put(b, "%s", h <= 4 || h == 23 ? " nachts"
                      : h <= 9            ? " morgens"
                      : h <= 11           ? " vormittags"
                      : h <= 13           ? " mittags"
                      : h <= 17           ? " nachmittags"
                                          : " abends");
    }
}

static void hp_fr(hp_buf_t *b, int h, int m, bool h12)
{
    int sh = m < 35 ? h : (h + 1) % 24;
    bool special = sh == 0 || sh == 12;         /* midi, minuit: no "heures" */
    hp_put(b, "Il est ");
    if (special) {
        hp_put(b, "%s", sh ? "midi" : "minuit");
    } else {
        int w = hp_h12(sh);
        hp_fr_num(b, w, true);
        hp_put(b, w == 1 ? " heure" : " heures");
    }
    if (m == 15) {
        hp_put(b, " et quart");
    } else if (m == 30) {
        hp_put(b, special ? " et demi" : " et demie");
    } else if (m == 45) {
        hp_put(b, " moins le quart");
    } else if (m > 0 && m < 35) {
        hp_put(b, " ");
        hp_fr_num(b, m, true);
    } else if (m >= 35) {
        hp_put(b, " moins ");
        hp_fr_num(b, 60 - m, true);
    }
    if (h12 && !special) {
        hp_put(b, "%s", h <= 11 ? " du matin" : h <= 17 ? " de l'après-midi" : " du soir");
    }
}

static void hp_it(hp_buf_t *b, int h, int m, bool h12)
{
    int sh = m < 40 ? h : (h + 1) % 24;
    bool special = sh == 0 || sh == 12;
    if (special) {
        hp_put(b, "È %s", sh ? "mezzogiorno" : "mezzanotte");
    } else if (hp_h12(sh) == 1) {
        hp_put(b, "È l'una");
    } else {
        hp_put(b, "Sono le ");
        hp_it_num(b, hp_h12(sh));
    }
    if (m == 15) {
        hp_put(b, " e un quarto");
    } else if (m == 30) {
        hp_put(b, " e mezza");
    } else if (m == 45) {
        hp_put(b, " meno un quarto");
    } else if (m > 0 && m < 40) {
        hp_put(b, " e ");
        hp_it_num(b, m);
    } else if (m >= 40) {
        hp_put(b, " meno ");
        hp_it_num(b, 60 - m);
    }
    if (h12 && !special) {
        hp_put(b, "%s", h <= 4   ? " di notte"
                      : h <= 11  ? " di mattina"
                      : h <= 17  ? " del pomeriggio"
                                 : " di sera");
    }
}

/* The time, h 0..23 and m 0..59, as a sentence with its full stop. h12: the
 * part of the day after it. False for a language without a phrase. */
static inline bool hp_time(int lang, int h, int m, bool h12, char *out, size_t n)
{
    hp_buf_t b = { out, n, 0 };
    if (!n) {
        return false;
    }
    out[0] = '\0';
    h = ((h % 24) + 24) % 24;
    m = ((m % 60) + 60) % 60;
    switch (lang) {
    case HP_ES: hp_es(&b, h, m, h12); break;
    case HP_EN: hp_en(&b, h, m, h12); break;
    case HP_DE: hp_de(&b, h, m, h12); break;
    case HP_FR: hp_fr(&b, h, m, h12); break;
    case HP_IT: hp_it(&b, h, m, h12); break;
    default: return false;
    }
    hp_put(&b, ".");
    return true;
}

/* -------------------------------------------------------------- the date -- */

/* Said: "Hoy es lunes veintiuno de diciembre." */
static inline bool hp_date(int lang, int wday, int mday, int mon, char *out, size_t n)
{
    hp_buf_t b = { out, n, 0 };
    if (!n) {
        return false;
    }
    out[0] = '\0';
    if (lang < 0 || lang >= HP_NVOICE || wday < 0 || wday > 6 || mon < 0 || mon > 11 ||
        mday < 1 || mday > 31) {
        return false;
    }
    const char *d = HP_DAYS[lang][wday], *mo = HP_MONTHS[lang][mon];
    switch (lang) {
    case HP_ES:
        hp_put(&b, "Hoy es %s ", d);
        hp_es_num(&b, mday);
        hp_put(&b, " de %s.", mo);
        break;
    case HP_EN:
        hp_put(&b, "Today is %s, %s ", d, mo);
        hp_en_ord(&b, mday);
        hp_put(&b, ".");
        break;
    case HP_DE:
        hp_put(&b, "Heute ist %s, der ", d);
        hp_de_ord(&b, mday);
        hp_put(&b, " %s.", mo);
        break;
    case HP_FR:
        hp_put(&b, "Nous sommes le %s ", d);
        if (mday == 1) {
            hp_put(&b, "premier");
        } else {
            hp_fr_num(&b, mday, false);
        }
        hp_put(&b, " %s.", mo);
        break;
    case HP_IT:
        hp_put(&b, "Oggi è %s ", d);
        if (mday == 1) {
            hp_put(&b, "primo");
        } else {
            hp_it_num(&b, mday);
        }
        hp_put(&b, " %s.", mo);
        break;
    }
    return true;
}

/* Written, two lines: "Lunes" and "21 de diciembre". False for a language
 * the face has no names for (the caller uses the firmware's). */
static inline bool hp_date_lines(int lang, int wday, int mday, int mon,
                                 char *day, size_t dn, char *date, size_t n)
{
    if (lang < 0 || lang >= HP_NLANG || wday < 0 || wday > 6 || mon < 0 || mon > 11 || !dn || !n) {
        return false;
    }
    snprintf(day, dn, "%s", HP_DAYS[lang][wday]);
    if (day[0] >= 'a' && day[0] <= 'z') {
        day[0] = (char)(day[0] - 'a' + 'A');
    }
    const char *mo = HP_MONTHS[lang][mon];
    switch (lang) {
    case HP_EN: snprintf(date, n, "%s %d", mo, mday); break;
    case HP_DE: snprintf(date, n, "%d. %s", mday, mo); break;
    case HP_ES:
    case HP_PT: snprintf(date, n, "%d de %s", mday, mo); break;
    default:    snprintf(date, n, "%d %s", mday, mo); break;
    }
    return true;
}
