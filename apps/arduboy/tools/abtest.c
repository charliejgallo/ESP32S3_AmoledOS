/*
 * AmoledOS - Arduboy: the app's machine against the reference (ref/), on
 * the Mac. tools/test.sh builds and runs it.
 *
 *   abtest fuzz [seed [programs]]     random programs, run in slices of random
 *                                     lengths: after every slice the registers,
 *                                     SREG, the I/O space, the RAM, the stack
 *                                     pointer, the cycle count, the display,
 *                                     the EEPROM and the sound must be equal
 *   abtest game file.hex [frames]     a game with random buttons, the same way,
 *                                     a sixtieth of a second at a time
 *   abtest uart file.hex              runs a program until it writes a 0 to the
 *                                     USART and prints what it wrote before
 */
#include "../main/ab_avr.h"
#include "ref/ref.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ab_mach_t m;
static ab_cold_t cold;
static uint8_t   flash[AB_FLASH_BYTES];
static uint32_t  dec[AB_FLASH_WORDS + 2];
static uint8_t   fx_a[8192], fx_b[8192];

static uint32_t rs = 1;
static uint32_t rnd(void)
{
    rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5;
    return rs;
}
static uint32_t below(uint32_t n) { return rnd() % n; }

static bool same(const char *what, long at)
{
    ref_view_t r;
    ref_view(&r);
    const char *bad = NULL;
    char more[96] = "";
    if (m.cycle != r.cycle) { bad = "cycle"; snprintf(more, sizeof more, "%llu, ref %llu", (unsigned long long)m.cycle, (unsigned long long)r.cycle); }
    else if (m.pc != r.pc) { bad = "pc"; snprintf(more, sizeof more, "%04x, ref %04x", m.pc, r.pc); }
    else if (m.sreg != r.sreg) { bad = "sreg"; snprintf(more, sizeof more, "%02x, ref %02x", m.sreg, r.sreg); }
    else if (m.sp != r.sp) bad = "sp";
    else if (m.sleeping != r.sleeping) bad = "sleeping";
    else if (m.n_irq != r.n_irq) bad = "interrupts";
    else if (m.sleep_cycles != r.sleep_cycles) bad = "time asleep";
    else if (memcmp(m.data, r.data, AB_RAM_END)) {
        bad = "data";
        for (int i = 0; i < AB_RAM_END; i++)
            if (m.data[i] != r.data[i]) { snprintf(more, sizeof more, "%03x: %02x, ref %02x", i, m.data[i], r.data[i]); break; }
    }
    else if (memcmp(cold.eeprom, r.eeprom, sizeof cold.eeprom)) bad = "eeprom";
    else if (memcmp(cold.gddram, r.gddram, sizeof cold.gddram)) bad = "display";
    else if (m.frames_done != r.frames_done || m.fr_n != r.fr_n || memcmp(cold.fr, r.fr, sizeof cold.fr)) bad = "frames";
    else if (memcmp(fx_a, fx_b, sizeof fx_a)) bad = "fx flash";
    if (!bad) {
        static int16_t a[AB_AUDIO_MAX], b[AB_AUDIO_MAX];
        int na = ab_audio_take(&m, a, AB_AUDIO_MAX), nb = ref_audio(b, AB_AUDIO_MAX);
        if (na != nb || memcmp(a, b, (size_t)na * 2)) bad = "sound";
    }
    if (bad) printf("DIFFERENT: %s, %ld: %s %s\n", what, at, bad, more);
    return !bad;
}

static void start(bool fx)
{
    /* through ab_load_hex() for the decoding: the machine has no other door */
    static char hex[AB_FLASH_BYTES / 16 * 48 + 64];
    char *p = hex;
    for (uint32_t a = 0; a < AB_FLASH_BYTES; a += 16) {
        uint8_t sum = (uint8_t)(16 + (a >> 8) + a);
        p += sprintf(p, ":10%04X00", a);
        for (int k = 0; k < 16; k++) { p += sprintf(p, "%02X", flash[a + (uint32_t)k]); sum = (uint8_t)(sum + flash[a + (uint32_t)k]); }
        p += sprintf(p, "%02X\n", (uint8_t)-sum);
    }
    p += sprintf(p, ":00000001FF\n");
    static uint8_t image[AB_FLASH_BYTES];
    memcpy(image, flash, sizeof image);
    char err[64];
    ab_init(&m, &cold, flash, dec);
    if (!ab_load_hex(&m, hex, (size_t)(p - hex), err, sizeof err)) { printf("hex: %s\n", err); exit(1); }
    for (size_t i = 0; i < sizeof fx_a; i++) fx_a[i] = fx_b[i] = (uint8_t)rnd();
    if (fx) ab_set_fx(&m, fx_a, sizeof fx_a);
    ab_reset(&m);
    ref_new(image, fx ? fx_b : NULL, sizeof fx_b);
}

/* ---- random programs ------------------------------------------------------ */

static uint16_t op_dr(uint16_t base, uint32_t d, uint32_t r)
{
    return (uint16_t)(base | (d & 31) << 4 | (r & 15) | (r & 16) << 5);
}
static uint16_t op_dk(uint16_t base, uint32_t d, uint32_t k)
{
    return (uint16_t)(base | (d & 15) << 4 | (k & 15) | (k & 0xF0) << 4);
}
static uint16_t op_br(bool set, uint32_t s, int k) { return (uint16_t)((set ? 0xF000 : 0xF400) | (k & 127) << 3 | (s & 7)); }

/* What avr-gcc writes and the decoder looks for, with random registers. */
static int idiom(uint16_t *o)
{
    static const uint16_t SUMS[6][2] = { { 0x0C00, 0x1C00 }, { 0x1800, 0x0800 }, { 0x1400, 0x0400 },
                                         { 0x1C00, 0x1C00 }, { 0x0400, 0x0400 }, { 0x2000, 0x2800 } };
    uint32_t d = below(32), r = below(32), e = d & 30, f = r & 30, c = 16 + below(16);
    switch (below(15)) {
    case 0: case 1: {
        const uint16_t *s = SUMS[below(6)];
        if (below(3)) { o[0] = op_dr(s[0], e, f); o[1] = op_dr(s[1], e + 1, f + 1); }
        else { o[0] = op_dr(s[0], d, r); o[1] = op_dr(s[1], below(32), below(32)); }
        return 2;
    }
    case 2: o[0] = op_dk(0x5000, e & 15, rnd()); o[1] = op_dk(0x4000, (e & 15) + 1, rnd()); return 2;
    case 3: o[0] = op_dk(0x3000, d, rnd()); o[1] = op_dr(0x0400, d + 1, r); return 2;
    case 4: o[0] = op_dk(0xE000, d, rnd()); o[1] = op_dk(0xE000, r, rnd()); return 2;
    case 5: case 6: case 7: {
        /* a loop of shifts: LSR, ASR, LSL, of a register or a pair */
        int n = 0, k = (int)below(3), two = below(3) != 0;
        o[n++] = op_dk(0xE000, c, below(4) ? below(20) : rnd());
        if (k == 2) { o[n++] = op_dr(0x0C00, e, e); if (two) o[n++] = op_dr(0x1C00, e + 1, e + 1); }
        else {
            o[n++] = (uint16_t)((k ? 0x9405 : 0x9406) | (two ? e + 1 : d) << 4);
            if (two) o[n++] = (uint16_t)(0x9407 | e << 4);
        }
        o[n++] = (uint16_t)(0x940A | c << 4);
        o[n] = op_br(false, below(8) ? 1 + below(2) : below(8), -(n - 0));
        return n + 1;
    }
    case 8: case 9: {
        /* LDD or STD of a pair, or of two of anything, by Y or Z */
        uint32_t q = below(63), y = below(2) ? 8 : 0, st = below(2) ? 0x200 : 0;
        bool up = st ? below(4) == 0 : below(4) != 0;
        for (int i = 0; i < 2; i++) {
            uint32_t qi = q + (uint32_t)(up ? i : 1 - i), di = (d & 30) + (uint32_t)(up ? i : 1 - i);
            o[i] = (uint16_t)(0x8000 | st | y | (di & 31) << 4 | (qi & 7) | (qi & 0x18) << 7 | (qi & 0x20) << 8);
        }
        return 2;
    }
    case 10: {
        uint32_t a = below(8) ? 0x100 + below(0xA04) : below(0x120), st = below(3) ? 0 : 0x200;
        o[0] = (uint16_t)(0x9000 | st | e << 4); o[1] = (uint16_t)a;
        o[2] = (uint16_t)(0x9000 | st | (e + 1) << 4); o[3] = (uint16_t)(a + 1);
        return 4;
    }
    case 11: for (int i = 0; i < 3; i++) o[i] = (uint16_t)((below(2) ? 0x920F : 0x900F) | below(32) << 4); return 3;
    case 12: o[0] = (uint16_t)(0x940A | d << 4); o[1] = op_br(below(2), 1 + below(2), (int)below(9) - 6); return 2;
    case 13: o[0] = (uint16_t)(0x9700 | below(256)); o[1] = op_br(below(2), 1, (int)below(9) - 6); return 2;
    default:
        /* a pointer into the RAM, so that loads and stores have somewhere */
        c = 10 + 2 * below(3);
        o[0] = op_dk(0xE000, c, rnd()); o[1] = op_dk(0xE000, c + 1, 1 + below(10));
        return 2;
    }
}

static void random_program(void)
{
    uint16_t w[AB_FLASH_WORDS];
    uint32_t n = 64u << below(9);           /* repeated: a short one goes round more */
    if (n > AB_FLASH_WORDS) n = AB_FLASH_WORDS;
    for (uint32_t i = 0; i < n;) {
        uint32_t k = below(100);
        if (k < 45) {
            uint16_t o[8];
            int c = idiom(o);
            for (int j = 0; j < c && i < n; j++) w[i++] = o[j];
        } else if (k < 50) w[i++] = op_br(below(2), below(8), (int)below(40) - 20);
        else if (k < 52) w[i++] = (uint16_t)(0xC000 | (rnd() & 0x1FFF));    /* RJMP, RCALL */
        else if (k < 54) w[i++] = (uint16_t)(below(2) ? 0x9508 : 0x9518);   /* RET, RETI */
        else if (k < 56) w[i++] = (uint16_t)(0x9408 | below(16) << 4);      /* BSET, BCLR */
        else if (k < 57) w[i++] = (uint16_t)(0xE000 | rnd() % 0x1000);
        else w[i++] = (uint16_t)rnd();
    }
    for (uint32_t i = 0; i < AB_FLASH_WORDS; i++) {
        flash[2 * i] = (uint8_t)w[i % n];
        flash[2 * i + 1] = (uint8_t)(w[i % n] >> 8);
    }
}

static int fuzz(uint32_t seed, int programs)
{
    uint64_t cycles = 0;
    for (int p = 0; p < programs; p++) {
        rs = seed + (uint32_t)p * 2654435761u;
        if (!rs) rs = 1;
        random_program();
        start(below(2));
        uint8_t ram[AB_RAM_END - 0x100];
        for (size_t i = 0; i < sizeof ram; i++) ram[i] = (uint8_t)rnd();
        memcpy(m.data + 0x100, ram, sizeof ram);
        ref_ram(ram, sizeof ram);
        for (int s = 0; s < 400; s++) {
            uint32_t c = below(3) ? 1 + below(24) : 1 + below(6000);
            uint8_t b = (uint8_t)(rnd() & 63);
            ab_set_buttons(&m, b);
            ref_buttons(b);
            uint32_t pc0 = m.pc, sp0 = m.sp, sreg0 = m.sreg;
            ab_run(&m, c);
            ref_run(c);
            char what[64];
            snprintf(what, sizeof what, "program %d of seed %u, slice", p, seed);
            if (!same(what, s)) {
                printf("  the slice: %u cycles from pc %04x, sp %04x, sreg %02x:", c, pc0, sp0, sreg0);
                for (uint32_t i = 0; i < 12; i++) printf(" %02x%02x", flash[2 * ((pc0 + i) & 0x3FFF) + 1], flash[2 * ((pc0 + i) & 0x3FFF)]);
                printf("\n");
                return 1;
            }
        }
        cycles += m.cycle;
    }
    printf("fuzz: %d programs, %llu cycles, equal\n", programs, (unsigned long long)cycles);
    return 0;
}

/* ---- a game --------------------------------------------------------------- */

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    rewind(f);
    char *t = malloc(*len + 1);
    if (fread(t, 1, *len, f) != *len) exit(1);
    t[*len] = 0;
    fclose(f);
    return t;
}

static void load(const char *path)
{
    size_t len;
    char err[96], *text = slurp(path, &len);
    ab_init(&m, &cold, flash, dec);
    if (!ab_load_hex(&m, text, len, err, sizeof err)) { printf("%s: %s\n", path, err); exit(1); }
    free(text);
    ab_reset(&m);
}

static int game(const char *path, int frames)
{
    load(path);
    ref_new(flash, NULL, 0);
    static uint8_t a[AB_W * AB_H], b[AB_W * AB_H];
    uint8_t btn = 0;
    for (int f = 0; f < frames; f++) {
        if (f % 7 == 0) btn = below(3) ? (uint8_t)(rnd() & rnd() & 63) : 0;
        ab_set_buttons(&m, btn);
        ref_buttons(btn);
        ab_run(&m, AB_CLOCK / 60);
        ref_run(AB_CLOCK / 60);
        if (!same(path, f)) return 1;
        ab_display_take(&m, a);
        ref_display(b);
        if (memcmp(a, b, sizeof a)) { printf("DIFFERENT: %s, frame %d: the picture\n", path, f); return 1; }
    }
    printf("%s: %d frames, %u drawn, equal\n", path, frames, m.frames_done);
    return 0;
}

static bool done;
static void uart(void *ctx, uint8_t c)
{
    (void)ctx;
    if (!c) done = true;
    else if (!done) putchar(c);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "fuzz"))
        return fuzz(argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) : 1, argc > 3 ? atoi(argv[3]) : 2000);
    if (argc > 2 && !strcmp(argv[1], "game")) return game(argv[2], argc > 3 ? atoi(argv[3]) : 1500);
    if (argc > 2 && !strcmp(argv[1], "uart")) {
        load(argv[2]);
        m.uart = uart;
        for (int i = 0; i < 6000 && !done; i++) ab_run(&m, AB_CLOCK / 60);
        return done ? 0 : 1;
    }
    fprintf(stderr, "usage: abtest fuzz [seed [programs]] | game file.hex [frames] | uart file.hex\n");
    return 2;
}
