/*
 * AmoledOS - Arduboy: a test card, not a game. Bare registers, no library.
 *
 *   - counts its starts in the EEPROM and shows the count: opened again, or
 *     reset, it must be one more; carried on from a state it must not move;
 *   - draws the buttons held, a frame and a ruler to judge the picture by,
 *     and a square of grey made by flickering;
 *   - plays a 1000 Hz tone (timer 3 on PC6) while A or B is held;
 *   - before all that, sums and prints through the USART the results of a
 *     few hundred multiplications, divisions and shifts that avr-gcc's
 *     library does, for `abtest uart` to compare with the Mac's own.
 *
 *   tools/test.sh builds it when there is an avr-gcc.
 */
#include <stdint.h>
#ifdef __AVR__
#include <avr/io.h>
#include <avr/eeprom.h>
#include <avr/pgmspace.h>
#define OUT(c) (UDR1 = (uint8_t)(c))
#else
#include <stdio.h>
#define OUT(c) putchar(c)
#endif

static void hex(uint32_t v)
{
    for (int8_t i = 28; i >= 0; i -= 4) OUT("0123456789abcdef"[(v >> i) & 15]);
    OUT('\n');
}

/* the same on both machines: fixed-width types only, no shift out of range */
static void arithmetic(void)
{
    volatile uint32_t seed = 12345;
    uint32_t h = 0;
    for (uint16_t i = 0; i < 400; i++) {
        seed = seed * 1103515245u + 12345u;
        uint32_t a = seed;
        seed = seed * 1103515245u + 12345u;
        uint32_t b = seed >> (seed & 15);
        int32_t sa = (int32_t)a, sb = (int32_t)b;
        uint16_t a16 = (uint16_t)(a >> 7), b16 = (uint16_t)(b >> 3) | 1;
        int16_t s16 = (int16_t)a16, t16 = (int16_t)b16;
        uint8_t a8 = (uint8_t)(a >> 11), b8 = (uint8_t)(b >> 5) | 1, n = (uint8_t)(a >> 27);
        h = h * 31 + a * b;
        h ^= a / (b | 1);
        h += (uint32_t)(sa % (sb | 1));
        h = h * 31 + (uint32_t)(sa >> n) + (a >> n) + (b << n);
        h ^= (uint16_t)(a16 * b16);
        h += (uint16_t)(a16 / b16) + (uint16_t)(a16 % b16);
        if (t16 != -1) h ^= (uint32_t)(int32_t)(int16_t)(s16 / t16);
        h += (uint8_t)(a8 / b8) + (uint8_t)((int8_t)a8 >> (n & 7)) + (uint8_t)(a8 << (n & 7));
        h = h << 5 | h >> 27;
        if (sa < sb) h ^= 0x5A5A;
        if (a < b) h += 77;
        if (s16 < (int16_t)(b16 >> 1)) h ^= 0x1234;
        if ((int8_t)a8 >= (int8_t)b8) h += 3;
        if (i % 40 == 0) hex(h);
    }
    hex(h);
    float f = 1.0f;
    for (uint8_t i = 1; i < 30; i++) f = f * 1.25f - (float)i / 3.0f;
    hex((uint32_t)(int32_t)(f * 16.0f));
}

#ifdef __AVR__
static uint8_t fb[1024];
static const uint8_t DIGITS[10][5] PROGMEM = {
    { 0x3E, 0x51, 0x49, 0x45, 0x3E }, { 0x00, 0x42, 0x7F, 0x40, 0x00 }, { 0x42, 0x61, 0x51, 0x49, 0x46 },
    { 0x21, 0x41, 0x45, 0x4B, 0x31 }, { 0x18, 0x14, 0x12, 0x7F, 0x10 }, { 0x27, 0x45, 0x45, 0x45, 0x39 },
    { 0x3C, 0x4A, 0x49, 0x49, 0x30 }, { 0x01, 0x71, 0x09, 0x05, 0x03 }, { 0x36, 0x49, 0x49, 0x49, 0x36 },
    { 0x06, 0x49, 0x49, 0x29, 0x1E },
};

static void spi(uint8_t b)
{
    SPDR = b;
    while (!(SPSR & (1 << SPIF))) { }
}

static void dot(uint8_t x, uint8_t y) { fb[(uint16_t)(y >> 3) * 128 + x] |= (uint8_t)(1 << (y & 7)); }

static void box(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t full)
{
    for (uint8_t j = 0; j < h; j++)
        for (uint8_t i = 0; i < w; i++)
            if (full || !i || !j || i == w - 1 || j == h - 1) dot(x + i, y + j);
}

static void digit(uint8_t x, uint8_t page, uint8_t d)
{
    for (uint8_t i = 0; i < 5; i++) fb[(uint16_t)page * 128 + x + i] = pgm_read_byte(&DIGITS[d][i]);
}

int main(void)
{
    DDRB |= 1 << 1 | 1 << 2;                        /* SCK, MOSI */
    DDRB |= 1 << 0;
    DDRD |= 1 << 4 | 1 << 6 | 1 << 7;               /* DC, CS, reset */
    DDRC |= 1 << 6;
    PORTD |= 1 << 7;
    PORTF |= 0xF0;                                  /* up, right, left, down: pull-ups */
    PORTE |= 1 << 6;                                /* A */
    PORTB |= 1 << 4;                                /* B */
    SPCR = 1 << SPE | 1 << MSTR;
    SPSR = 1 << SPI2X;
    PORTD &= (uint8_t)~(1 << 6 | 1 << 4);
    static const uint8_t INIT[] PROGMEM = { 0xD5, 0xF0, 0x8D, 0x14, 0xA1, 0xC8, 0x81, 0xCF, 0xD9, 0xF1, 0xAF, 0x20, 0x00 };
    for (uint8_t i = 0; i < sizeof INIT; i++) spi(pgm_read_byte(&INIT[i]));
    PORTD |= 1 << 4;

    arithmetic();
    OUT(0);

    uint16_t starts = eeprom_read_word((const uint16_t *)16);
    starts = starts == 0xFFFF ? 1 : starts + 1;
    eeprom_write_word((uint16_t *)16, starts);

    OCR3A = 7999;                                   /* 16 MHz / 2 / 8000 = 1000 Hz */
    TCCR3B = 1 << WGM32 | 1 << CS30;
    for (;;) {
        for (uint16_t i = 0; i < sizeof fb; i++) fb[i] = 0;
        box(0, 0, 128, 64, 0);
        for (uint8_t x = 4; x < 124; x += 2) dot(x, 2);
        uint16_t v = starts;
        for (int8_t k = 4; k >= 0; k--, v /= 10) digit((uint8_t)(8 + 7 * k), 1, (uint8_t)(v % 10));
        uint8_t f = (uint8_t)~PINF, a = !(PINE & (1 << 6)), b = !(PINB & (1 << 4));
        box(24, 26, 8, 8, f & 0x80);
        box(24, 46, 8, 8, f & 0x10);
        box(14, 36, 8, 8, f & 0x20);
        box(34, 36, 8, 8, f & 0x40);
        box(84, 40, 12, 12, a);
        box(104, 30, 12, 12, b);
        TCCR3A = a || b ? 1 << COM3A0 : 0;
        /* six pictures, the square in every other one */
        for (uint8_t k = 0; k < 6; k++) {
            for (uint8_t y = 3; y < 7; y++)
                for (uint8_t x = 56; x < 72; x++) fb[(uint16_t)y * 128 + x] = k & 1 ? 0xFF : 0;
            for (uint16_t i = 0; i < sizeof fb; i++) spi(fb[i]);
        }
    }
}
#else
int main(void) { arithmetic(); return 0; }
#endif
