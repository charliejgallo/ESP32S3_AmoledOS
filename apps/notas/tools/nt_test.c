/*
 * Tests of nt_doc.c on the Mac, without the firmware or the simulator:
 *
 *     cc -I apps/notas/main apps/notas/tools/nt_test.c apps/notas/main/nt_doc.c \
 *        -o /tmp/nt_test && /tmp/nt_test
 */
#include "nt_doc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static nd_doc_t D;
static char buf[4096];
static size_t len;

static void load(const char *s)
{
    len = strlen(s);
    memcpy(buf, s, len);
    nd_parse(&D, buf, len);
}

static bool is(const char *expect)
{
    bool ok = len == strlen(expect) && memcmp(buf, expect, len) == 0;
    if (!ok) {
        printf("  got [%.*s]\n  want [%s]\n", (int)len, buf, expect);
    }
    return ok;
}

int main(void)
{
    /* tagged entries, ticks, a note with an escaped '#' */
    load("# list: Súper\n- [ ] Leche\n- [x] Pan\n\n# note: Ideas\n\nuna\n\\# dos\n\n");
    CHECK(D.n_entries == 2);
    CHECK(D.entry[0].is_list && strcmp(D.entry[0].title, "Súper") == 0);
    CHECK(D.entry[0].n_items == 2 && D.entry[0].n_done == 1);
    CHECK(strcmp(nd_items(&D, 0)[0].text, "Leche") == 0 && !nd_items(&D, 0)[0].done);
    CHECK(strcmp(nd_items(&D, 0)[1].text, "Pan") == 0 && nd_items(&D, 0)[1].done);
    CHECK(!D.entry[1].is_list && strcmp(D.entry[1].title, "Ideas") == 0);
    char note[64];
    nd_note_text(&D, 1, buf, note, sizeof note);
    CHECK(strcmp(note, "una\n# dos") == 0);

    /* ticking is one byte */
    CHECK(nd_toggle(&D, 0, 0, buf, &len, sizeof buf));
    CHECK(is("# list: Súper\n- [x] Leche\n- [x] Pan\n\n# note: Ideas\n\nuna\n\\# dos\n\n"));
    nd_parse(&D, buf, len);
    CHECK(nd_toggle(&D, 0, 1, buf, &len, sizeof buf));
    CHECK(is("# list: Súper\n- [x] Leche\n- [ ] Pan\n\n# note: Ideas\n\nuna\n\\# dos\n\n"));

    /* clearing deletes only the ticked lines */
    nd_parse(&D, buf, len);
    CHECK(nd_clear_done(&D, 0, buf, &len) == 1);
    CHECK(is("# list: Súper\n- [ ] Pan\n\n# note: Ideas\n\nuna\n\\# dos\n\n"));

    /* untagged: a checkbox makes a list; plain lines in it are items */
    load("# Compras\r\nyerba\r\n- azúcar\r\n[X] café\r\n");
    CHECK(D.n_entries == 1 && D.entry[0].is_list && D.entry[0].n_items == 3);
    CHECK(strcmp(nd_items(&D, 0)[1].text, "azúcar") == 0);
    CHECK(nd_items(&D, 0)[2].done);
    CHECK(nd_toggle(&D, 0, 1, buf, &len, sizeof buf));
    CHECK(is("# Compras\r\nyerba\r\n- [x] azúcar\r\n[X] café\r\n"));
    nd_parse(&D, buf, len);
    CHECK(nd_items(&D, 0)[1].done && D.entry[0].n_done == 2);
    CHECK(nd_clear_done(&D, 0, buf, &len) == 2);
    CHECK(is("# Compras\r\nyerba\r\n"));

    /* untagged with no checkbox is a note; text before the first header too */
    load("\xEF\xBB\xBFsuelto\n# Hola\ntexto\n# list: Vacía\n");
    CHECK(D.n_entries == 3);
    CHECK(!D.entry[0].is_list && D.entry[0].title[0] == '\0');
    CHECK(!D.entry[1].is_list);
    CHECK(D.entry[2].is_list && D.entry[2].n_items == 0);

    /* no line end at the end of the file */
    load("# list: A\n- [ ] uno");
    CHECK(D.entry[0].n_items == 1);
    CHECK(nd_toggle(&D, 0, 0, buf, &len, sizeof buf));
    CHECK(is("# list: A\n- [x] uno"));
    nd_parse(&D, buf, len);
    CHECK(nd_clear_done(&D, 0, buf, &len) == 1);
    CHECK(is("# list: A\n"));

    /* "[link]" is not a checkbox; "[ ]" alone is an empty item */
    load("# list: B\n[link] x\n[ ]\n");
    CHECK(D.entry[0].n_items == 2 && nd_items(&D, 0)[0].box < 0);
    CHECK(nd_items(&D, 0)[1].box >= 0 && nd_items(&D, 0)[1].text[0] == '\0');

    /* tags in Spanish and any case */
    load("## LISTA:  Ferretería \n tornillos\n# Nota: N\n- [ ] no es lista\n");
    CHECK(D.entry[0].is_list && strcmp(D.entry[0].title, "Ferretería") == 0);
    CHECK(!D.entry[1].is_list);

    /* folding */
    char f[64] = "a\xE2\x80\x94" "b \xE2\x80\x9C" "c\xE2\x80\x9D \xE2\x80\xA6";
    nd_fold(f);
    CHECK(strcmp(f, "a-b \"c\" ...") == 0);

    /* a long title is cut on a character */
    char big[200] = "# list: ";
    for (int i = 0; i < 40; i++) {
        strcat(big, "ñ");
    }
    strcat(big, "\n");
    load(big);
    CHECK(strlen(D.entry[0].title) == ND_TITLE_MAX - 1 || strlen(D.entry[0].title) == ND_TITLE_MAX - 2);
    CHECK(strlen(D.entry[0].title) % 2 == 0);

    printf(fails ? "%d FAILED\n" : "ok\n", fails);
    return fails ? 1 : 0;
}
