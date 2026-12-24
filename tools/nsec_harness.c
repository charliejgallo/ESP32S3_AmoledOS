/* aos_mdns_nsec.h on the Mac:
 *   cc -Wall -Wextra -fsanitize=address,undefined -Icomponents/aos_hal tools/nsec_harness.c -o /tmp/ns && /tmp/ns */
#include "aos_mdns_nsec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(what, ok) do { if (!(ok)) { bad++; printf("BAD %s\n", what); } } while (0)

static uint8_t d[600];
static size_t  n;
static void put(const void *p, size_t l) { memcpy(d + n, p, l); n += l; }
static void head(int resp, int qd, int an, int ar)
{
    n = 0;
    const uint8_t h[12] = { 0, 0, resp ? 0x84 : 0, 0, 0, (uint8_t)qd, 0, (uint8_t)an, 0, 0, 0, (uint8_t)ar };
    put(h, 12);
}
#define NAME "\x07" "charlie" "\x05" "local"           /* with its final 0 */
static void a_rec(int ttl) { const uint8_t r[] = { 0, 1, 0x80, 1, 0, 0, 0, (uint8_t)ttl, 0, 4, 192, 168, 1, 7 }; put(r, sizeof r); }

int main(void)
{
    head(1, 0, 1, 0); put(NAME, 15); a_rec(120);
    size_t was = n, m = aos_nsec_add(d, n, sizeof d);
    const uint8_t want[] = { 0xC0, 12, 0, 47, 0x80, 1, 0, 0, 0, 120, 0, 5, 0xC0, 12, 0, 1, 0x40 };
    CHECK("plain A answer", m == was + 17 && !memcmp(d + was, want, 17) && d[11] == 1);
    CHECK("not twice", aos_nsec_add(d, m, sizeof d) == m);

    head(0, 1, 0, 0); put(NAME "\0\0\x1c\0\x01", 19);
    CHECK("a question is left alone", aos_nsec_add(d, n, sizeof d) == n);

    head(1, 1, 1, 0); put(NAME, 15); put("\0\x1c\0\x01", 4); put("\xC0\x0C", 2); a_rec(120);
    was = n; m = aos_nsec_add(d, n, sizeof d);
    CHECK("name by pointer, after a question", m == was + 17 && d[was] == 0xC0 && d[was + 1] == 12);

    head(1, 0, 1, 0); put(NAME, 15); a_rec(0);
    CHECK("a goodbye is left alone", aos_nsec_add(d, n, sizeof d) == n);

    head(1, 0, 2, 0); put(NAME, 15); a_rec(120);
    put("\xC0\x0C\0\x1c\x80\x01\0\0\0\x78\0\x10", 12); put(NAME NAME, 16);
    CHECK("with an AAAA it is left alone", aos_nsec_add(d, n, sizeof d) == n);

    head(1, 0, 1, 0); put(NAME, 15); a_rec(120);
    CHECK("no room", aos_nsec_add(d, n, n + 16) == n);

    /* anything at all: never outside its bounds (the sanitizer looks) */
    srand(7);
    for (int i = 0; i < 400000; i++) {
        size_t l = (size_t)rand() % 80;
        uint8_t *p = malloc(l + 17);
        for (size_t k = 0; k < l; k++) p[k] = (uint8_t)(rand() % 5 ? rand() % 4 : rand());
        if (l > 2) p[2] |= 0x80;
        size_t r = aos_nsec_add(p, l, l + 17);
        CHECK("length", r == l || r == l + 17);
        free(p);
    }
    puts(bad ? "BAD" : "all ok");
    return bad != 0;
}
