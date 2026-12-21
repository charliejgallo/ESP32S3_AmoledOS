/*
 * The Talking face's phrases, on the Mac:
 *
 *   cc -O2 -Wall -Wextra -I faces/face_hablada/main \
 *      faces/face_hablada/test/phrase_check.c -o /tmp/phrase_check && /tmp/phrase_check
 *
 * Checks the phrases written below by hand (the edges: o'clock, the
 * quarters, the half, one o'clock, 0 and 12, noon and midnight, the minutes
 * either side of where a language turns to the next hour, the part of the
 * day), then every minute of the day in every language and both clocks:
 * nothing empty, nothing cut short, no double space, a full stop at the end,
 * and with the 12-hour clock no two minutes of the day said alike. The dates
 * too, every day of the year.
 *
 *   /tmp/phrase_check --table           every minute, every language
 *   /tmp/phrase_check --table fr 12     one language, the 12-hour clock
 *
 * Exits 1 on any failure.
 */
#include "hablada_phrase.h"

#include <stdlib.h>

static int fails;

static void expect_time(int lang, int h, int m, bool h12, const char *want)
{
    char got[160];
    hp_time(lang, h, m, h12, got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("FAIL %s %02d:%02d%s\n  want \"%s\"\n  got  \"%s\"\n", hp_code(lang), h, m,
               h12 ? " (12 h)" : "", want, got);
        fails++;
    }
}

static void expect_date(int lang, int wday, int mday, int mon, const char *want)
{
    char got[160];
    hp_date(lang, wday, mday, mon, got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("FAIL %s date %d/%d\n  want \"%s\"\n  got  \"%s\"\n", hp_code(lang), mday, mon + 1, want, got);
        fails++;
    }
}

static void expect_lines(int lang, int wday, int mday, int mon, const char *wd, const char *wdate)
{
    char d[40], t[60];
    hp_date_lines(lang, wday, mday, mon, d, sizeof(d), t, sizeof(t));
    if (strcmp(d, wd) != 0 || strcmp(t, wdate) != 0) {
        printf("FAIL %s lines\n  want \"%s\" / \"%s\"\n  got  \"%s\" / \"%s\"\n", hp_code(lang), wd, wdate, d, t);
        fails++;
    }
}

static void cases(void)
{
    /* es */
    expect_time(HP_ES, 10, 15, false, "Son las diez y cuarto.");
    expect_time(HP_ES, 13, 5, false, "Es la una y cinco.");
    expect_time(HP_ES, 1, 5, false, "Es la una y cinco.");
    expect_time(HP_ES, 7, 50, false, "Son las ocho menos diez.");
    expect_time(HP_ES, 10, 0, false, "Son las diez en punto.");
    expect_time(HP_ES, 10, 30, false, "Son las diez y media.");
    expect_time(HP_ES, 10, 45, false, "Son las once menos cuarto.");
    expect_time(HP_ES, 10, 34, false, "Son las diez y treinta y cuatro.");
    expect_time(HP_ES, 10, 35, false, "Son las once menos veinticinco.");
    expect_time(HP_ES, 10, 21, false, "Son las diez y veintiuno.");
    expect_time(HP_ES, 10, 1, false, "Son las diez y uno.");
    expect_time(HP_ES, 10, 59, false, "Son las once menos uno.");
    expect_time(HP_ES, 0, 0, false, "Son las doce en punto.");
    expect_time(HP_ES, 12, 0, false, "Son las doce en punto.");
    expect_time(HP_ES, 0, 40, false, "Es la una menos veinte.");
    expect_time(HP_ES, 12, 40, false, "Es la una menos veinte.");
    expect_time(HP_ES, 23, 45, false, "Son las doce menos cuarto.");
    expect_time(HP_ES, 0, 0, true, "Son las doce en punto de la noche.");
    expect_time(HP_ES, 12, 0, true, "Son las doce en punto del mediodía.");
    expect_time(HP_ES, 3, 20, true, "Son las tres y veinte de la madrugada.");
    expect_time(HP_ES, 11, 45, true, "Son las doce menos cuarto de la mañana.");
    expect_time(HP_ES, 17, 30, true, "Son las cinco y media de la tarde.");
    expect_time(HP_ES, 22, 10, true, "Son las diez y diez de la noche.");
    expect_time(HP_ES, 13, 0, true, "Es la una en punto de la tarde.");
    /* en */
    expect_time(HP_EN, 10, 15, false, "It's a quarter past ten.");
    expect_time(HP_EN, 10, 20, false, "It's ten twenty.");
    expect_time(HP_EN, 10, 5, false, "It's ten oh five.");
    expect_time(HP_EN, 10, 0, false, "It's ten o'clock.");
    expect_time(HP_EN, 10, 30, false, "It's half past ten.");
    expect_time(HP_EN, 10, 45, false, "It's a quarter to eleven.");
    expect_time(HP_EN, 10, 47, false, "It's ten forty-seven.");
    expect_time(HP_EN, 13, 1, false, "It's one oh one.");
    expect_time(HP_EN, 0, 0, false, "It's midnight.");
    expect_time(HP_EN, 12, 0, true, "It's noon.");
    expect_time(HP_EN, 0, 15, true, "It's a quarter past twelve at night.");
    expect_time(HP_EN, 11, 45, true, "It's a quarter to twelve in the morning.");
    expect_time(HP_EN, 23, 45, false, "It's a quarter to twelve.");
    expect_time(HP_EN, 15, 10, true, "It's three ten in the afternoon.");
    expect_time(HP_EN, 19, 30, true, "It's half past seven in the evening.");
    /* de */
    expect_time(HP_DE, 10, 15, false, "Es ist Viertel nach zehn.");
    expect_time(HP_DE, 10, 30, false, "Es ist halb elf.");
    expect_time(HP_DE, 10, 0, false, "Es ist zehn Uhr.");
    expect_time(HP_DE, 1, 0, false, "Es ist ein Uhr.");
    expect_time(HP_DE, 13, 15, false, "Es ist Viertel nach eins.");
    expect_time(HP_DE, 12, 30, false, "Es ist halb eins.");
    expect_time(HP_DE, 0, 30, false, "Es ist halb eins.");
    expect_time(HP_DE, 10, 25, false, "Es ist fünf vor halb elf.");
    expect_time(HP_DE, 10, 35, false, "Es ist fünf nach halb elf.");
    expect_time(HP_DE, 10, 20, false, "Es ist zwanzig nach zehn.");
    expect_time(HP_DE, 10, 40, false, "Es ist zwanzig vor elf.");
    expect_time(HP_DE, 10, 45, false, "Es ist Viertel vor elf.");
    expect_time(HP_DE, 10, 3, false, "Es ist drei nach zehn.");
    expect_time(HP_DE, 10, 23, false, "Es ist sieben vor halb elf.");
    expect_time(HP_DE, 10, 59, false, "Es ist eine Minute vor elf.");
    expect_time(HP_DE, 10, 1, false, "Es ist eine Minute nach zehn.");
    expect_time(HP_DE, 23, 55, false, "Es ist fünf vor zwölf.");
    expect_time(HP_DE, 0, 0, false, "Es ist Mitternacht.");
    expect_time(HP_DE, 22, 30, true, "Es ist halb elf abends.");
    expect_time(HP_DE, 7, 15, true, "Es ist Viertel nach sieben morgens.");
    expect_time(HP_DE, 12, 0, true, "Es ist zwölf Uhr mittags.");
    expect_time(HP_DE, 15, 0, true, "Es ist drei Uhr nachmittags.");
    /* fr */
    expect_time(HP_FR, 10, 15, false, "Il est dix heures et quart.");
    expect_time(HP_FR, 10, 30, false, "Il est dix heures et demie.");
    expect_time(HP_FR, 10, 0, false, "Il est dix heures.");
    expect_time(HP_FR, 1, 0, false, "Il est une heure.");
    expect_time(HP_FR, 13, 10, false, "Il est une heure dix.");
    expect_time(HP_FR, 10, 45, false, "Il est onze heures moins le quart.");
    expect_time(HP_FR, 10, 40, false, "Il est onze heures moins vingt.");
    expect_time(HP_FR, 10, 21, false, "Il est dix heures vingt et une.");
    expect_time(HP_FR, 10, 1, false, "Il est dix heures une.");
    expect_time(HP_FR, 10, 59, false, "Il est onze heures moins une.");
    expect_time(HP_FR, 12, 0, false, "Il est midi.");
    expect_time(HP_FR, 0, 0, false, "Il est minuit.");
    expect_time(HP_FR, 12, 30, false, "Il est midi et demi.");
    expect_time(HP_FR, 0, 30, true, "Il est minuit et demi.");
    expect_time(HP_FR, 11, 45, true, "Il est midi moins le quart.");
    expect_time(HP_FR, 23, 50, false, "Il est minuit moins dix.");
    expect_time(HP_FR, 0, 40, true, "Il est une heure moins vingt du matin.");
    expect_time(HP_FR, 15, 15, true, "Il est trois heures et quart de l'après-midi.");
    expect_time(HP_FR, 20, 0, true, "Il est huit heures du soir.");
    /* it */
    expect_time(HP_IT, 10, 15, false, "Sono le dieci e un quarto.");
    expect_time(HP_IT, 1, 0, false, "È l'una.");
    expect_time(HP_IT, 13, 20, false, "È l'una e venti.");
    expect_time(HP_IT, 10, 30, false, "Sono le dieci e mezza.");
    expect_time(HP_IT, 10, 0, false, "Sono le dieci.");
    expect_time(HP_IT, 10, 35, false, "Sono le dieci e trentacinque.");
    expect_time(HP_IT, 10, 40, false, "Sono le undici meno venti.");
    expect_time(HP_IT, 10, 45, false, "Sono le undici meno un quarto.");
    expect_time(HP_IT, 10, 21, false, "Sono le dieci e ventuno.");
    expect_time(HP_IT, 10, 28, false, "Sono le dieci e ventotto.");
    expect_time(HP_IT, 10, 23, false, "Sono le dieci e ventitré.");
    expect_time(HP_IT, 12, 0, false, "È mezzogiorno.");
    expect_time(HP_IT, 0, 0, false, "È mezzanotte.");
    expect_time(HP_IT, 0, 15, true, "È mezzanotte e un quarto.");
    expect_time(HP_IT, 11, 45, false, "È mezzogiorno meno un quarto.");
    expect_time(HP_IT, 0, 50, true, "È l'una meno dieci di notte.");
    expect_time(HP_IT, 8, 5, true, "Sono le otto e cinque di mattina.");
    expect_time(HP_IT, 16, 30, true, "Sono le quattro e mezza del pomeriggio.");
    expect_time(HP_IT, 21, 0, true, "Sono le nove di sera.");
    /* the dates: 21 December 2026 is a Monday */
    expect_date(HP_ES, 1, 21, 11, "Hoy es lunes veintiuno de diciembre.");
    expect_date(HP_ES, 4, 1, 0, "Hoy es jueves uno de enero.");
    expect_date(HP_EN, 1, 21, 11, "Today is Monday, December twenty-first.");
    expect_date(HP_EN, 0, 2, 7, "Today is Sunday, August second.");
    expect_date(HP_EN, 3, 30, 8, "Today is Wednesday, September thirtieth.");
    expect_date(HP_DE, 1, 21, 11, "Heute ist Montag, der einundzwanzigste Dezember.");
    expect_date(HP_DE, 2, 3, 2, "Heute ist Dienstag, der dritte März.");
    expect_date(HP_DE, 5, 7, 4, "Heute ist Freitag, der siebte Mai.");
    expect_date(HP_DE, 6, 31, 9, "Heute ist Samstag, der einunddreißigste Oktober.");
    expect_date(HP_FR, 1, 21, 11, "Nous sommes le lundi vingt et un décembre.");
    expect_date(HP_FR, 4, 1, 0, "Nous sommes le jeudi premier janvier.");
    expect_date(HP_IT, 1, 21, 11, "Oggi è lunedì ventuno dicembre.");
    expect_date(HP_IT, 4, 1, 0, "Oggi è giovedì primo gennaio.");
    expect_date(HP_IT, 3, 28, 9, "Oggi è mercoledì ventotto ottobre.");
    expect_lines(HP_ES, 1, 21, 11, "Lunes", "21 de diciembre");
    expect_lines(HP_EN, 1, 21, 11, "Monday", "December 21");
    expect_lines(HP_DE, 1, 21, 11, "Montag", "21. Dezember");
    expect_lines(HP_FR, 1, 21, 11, "Lundi", "21 décembre");
    expect_lines(HP_IT, 1, 21, 11, "Lunedì", "21 dicembre");
    expect_lines(HP_PT, 1, 21, 11, "Segunda-feira", "21 de dezembro");
    /* the codes */
    if (hp_lang("es") != HP_ES || hp_lang("en-US") != HP_EN || hp_lang("de_DE") != HP_DE ||
        hp_lang("fr") != HP_FR || hp_lang("it") != HP_IT || hp_lang("pt") != HP_PT ||
        hp_lang("xx") != -1 || hp_lang("e") != -1 || hp_lang(NULL) != -1) {
        printf("FAIL hp_lang\n");
        fails++;
    }
    char tmp[32];
    if (hp_time(HP_PT, 10, 15, false, tmp, sizeof(tmp)) || hp_time(-1, 10, 15, false, tmp, sizeof(tmp))) {
        printf("FAIL a phrase for a language without one\n");
        fails++;
    }
}

/* every minute, both clocks: well formed; with 12 h, all different */
static void sweep(void)
{
    static char seen[1440][160];
    for (int lang = 0; lang < HP_NVOICE; lang++) {
        for (int h12 = 0; h12 < 2; h12++) {
            for (int t = 0; t < 1440; t++) {
                char *s = seen[t];
                if (!hp_time(lang, t / 60, t % 60, h12, s, sizeof(seen[t]))) {
                    printf("FAIL %s %02d:%02d no phrase\n", hp_code(lang), t / 60, t % 60);
                    fails++;
                    continue;
                }
                size_t n = strlen(s);
                if (n < 8 || n > 120 || s[n - 1] != '.' || strstr(s, "  ") || s[0] == ' ' ||
                    strstr(s, " .") || strstr(s, "(null)")) {
                    printf("FAIL %s %02d:%02d malformed \"%s\"\n", hp_code(lang), t / 60, t % 60, s);
                    fails++;
                }
                if (h12) {
                    for (int u = 0; u < t; u++) {
                        if (strcmp(seen[u], s) == 0) {
                            printf("FAIL %s 12 h: %02d:%02d and %02d:%02d both \"%s\"\n", hp_code(lang),
                                   u / 60, u % 60, t / 60, t % 60, s);
                            fails++;
                            break;
                        }
                    }
                }
            }
            /* with 24 h a phrase means one of two times twelve hours apart */
            if (!h12) {
                for (int t = 0; t < 720; t++) {
                    for (int u = t + 1; u < 1440; u++) {
                        if (u != t + 720 && strcmp(seen[u], seen[t]) == 0) {
                            printf("FAIL %s 24 h: %02d:%02d and %02d:%02d both \"%s\"\n", hp_code(lang),
                                   t / 60, t % 60, u / 60, u % 60, seen[t]);
                            fails++;
                        }
                    }
                }
            }
        }
        /* every day of a leap year */
        static const int DAYS[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        for (int mon = 0, wd = 3; mon < 12; mon++) {
            for (int d = 1; d <= DAYS[mon]; d++, wd = (wd + 1) % 7) {
                char s[160];
                if (!hp_date(lang, wd, d, mon, s, sizeof(s)) || strlen(s) < 10 || strstr(s, "  ") ||
                    s[strlen(s) - 1] != '.') {
                    printf("FAIL %s date %d/%d \"%s\"\n", hp_code(lang), d, mon + 1, s);
                    fails++;
                }
            }
        }
    }
}

static void table(const char *only, int clock)
{
    for (int lang = 0; lang < HP_NVOICE; lang++) {
        if (only && hp_lang(only) != lang) {
            continue;
        }
        for (int h12 = 0; h12 < 2; h12++) {
            if (clock && (clock == 12) != h12) {
                continue;
            }
            for (int t = 0; t < 1440; t++) {
                char s[160];
                hp_time(lang, t / 60, t % 60, h12, s, sizeof(s));
                printf("%s %s %02d:%02d  %s\n", hp_code(lang), h12 ? "12" : "24", t / 60, t % 60, s);
            }
        }
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--table") == 0) {
        table(argc > 2 ? argv[2] : NULL, argc > 3 ? atoi(argv[3]) : 0);
        return 0;
    }
    cases();
    sweep();
    if (fails) {
        printf("%d failed\n", fails);
        return 1;
    }
    printf("ok: the hand-written phrases, %d languages x 1440 minutes x 2 clocks, 366 dates\n", HP_NVOICE);
    return 0;
}
