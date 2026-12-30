/*
 * AmoledOS - Arduboy: the machine (ab_avr.h has the overview).
 *
 * Layout of this file: the instruction decoder, the data space and its
 * I/O registers, the timers, the other peripherals (SPI and what hangs
 * from it, EEPROM, ADC, watchdog), the interrupts, the interpreter, and
 * the outer loop that runs the interpreter between peripheral events.
 */
/* -O2 for the interpreter (the .so is built -Os), and no cross-jumping or
 * tail merging: GCC would otherwise fold the dispatch at the end of every
 * handler into one shared indirect jump, which a branch predictor cannot
 * learn (measured on the P4's code: 16 jumps instead of 90). */
#pragma GCC optimize("O2", "no-crossjumping", "no-tree-tail-merge")

#include "ab_avr.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * Data space addresses (ATmega32U4)
 * ------------------------------------------------------------------------ */
enum {
    PINB = 0x23, DDRB, PORTB, PINC, DDRC, PORTC, PIND, DDRD, PORTD, PINE, DDRE, PORTE, PINF, DDRF, PORTF,
    TIFR0 = 0x35, TIFR1 = 0x36, TIFR3 = 0x38, TIFR4 = 0x39,
    EECR = 0x3F, EEDR = 0x40, EEARL = 0x41, EEARH = 0x42,
    TCCR0A = 0x44, TCCR0B = 0x45, TCNT0 = 0x46, OCR0A = 0x47, OCR0B = 0x48,
    PLLCSR = 0x49, SPCR = 0x4C, SPSR = 0x4D, SPDR = 0x4E, PLLFRQ = 0x52, SMCR = 0x53,
    MCUSR = 0x54, SPL = 0x5D, SPH = 0x5E, SREG = 0x5F,
    WDTCSR = 0x60, TIMSK0 = 0x6E, TIMSK1 = 0x6F, TIMSK3 = 0x71, TIMSK4 = 0x72,
    ADCL = 0x78, ADCH = 0x79, ADCSRA = 0x7A, ADMUX = 0x7C,
    TCCR1A = 0x80, TCCR1B = 0x81, TCNT1L = 0x84, TCNT1H = 0x85, ICR1L = 0x86, ICR1H = 0x87,
    OCR1AL = 0x88, OCR1CH = 0x8D,
    TCCR3A = 0x90, TCCR3B = 0x91, TCNT3L = 0x94, TCNT3H = 0x95, ICR3L = 0x96, ICR3H = 0x97,
    OCR3AL = 0x98, OCR3CH = 0x9D,
    TCNT4 = 0xBE, TC4H = 0xBF, TCCR4A = 0xC0, TCCR4B = 0xC1, TCCR4C = 0xC2, TCCR4D = 0xC3, TCCR4E = 0xC4,
    OCR4A = 0xCF, OCR4B = 0xD0, OCR4C = 0xD1, OCR4D = 0xD2,
    USBSTA = 0xD9, UDINT = 0xE1, UEINTX = 0xE8,
};

/* SREG bits */
#define SC 0x01
#define SZ 0x02
#define SN 0x04
#define SV 0x08
#define SS 0x10
#define SH 0x20
#define ST 0x40
#define SI 0x80

#define NEVER UINT64_MAX

/* The program changed something the peripherals' plan depends on: the
 * interpreter stops after this instruction and the plan is made again. */
#define DIRTY(m) do { (m)->brk = true; (m)->dirty = true; } while (0)

/* ---------------------------------------------------------------------------
 * The decoder
 * ------------------------------------------------------------------------ */
enum {
    OP_NOP, OP_MOVW, OP_MULS, OP_MULSU, OP_FMUL, OP_FMULS, OP_FMULSU,
    OP_CPC, OP_SBC, OP_ADD, OP_CPSE, OP_CP, OP_SUB, OP_ADC, OP_AND, OP_EOR, OP_OR, OP_MOV,
    OP_CPI, OP_SBCI, OP_SUBI, OP_ORI, OP_ANDI,
    OP_LDDY, OP_LDDZ, OP_STDY, OP_STDZ, OP_LDS, OP_STS,
    OP_LDZP, OP_LDMZ, OP_LPMZ, OP_LPMZP, OP_LDYP, OP_LDMY, OP_LDX, OP_LDXP, OP_LDMX, OP_POP,
    OP_STZP, OP_STMZ, OP_STYP, OP_STMY, OP_STX, OP_STXP, OP_STMX, OP_PUSH,
    OP_COM, OP_NEG, OP_SWAP, OP_INC, OP_ASR, OP_LSR, OP_ROR, OP_DEC,
    OP_BSET, OP_BCLR, OP_SEI, OP_RET, OP_RETI, OP_SLEEP, OP_WDR, OP_LPM0, OP_IJMP, OP_ICALL,
    OP_JMP, OP_CALL, OP_ADIW, OP_SBIW, OP_CBI, OP_SBIC, OP_SBI, OP_SBIS, OP_MUL,
    OP_IN, OP_OUT, OP_RJMP, OP_RCALL, OP_LDI, OP_BRBS, OP_BRBC, OP_BLD, OP_BST, OP_SBRC, OP_SBRS,
};

static bool two_words(uint8_t op)
{
    return op == OP_LDS || op == OP_STS || op == OP_JMP || op == OP_CALL;
}

static const uint8_t OPS1[4] = { OP_CPSE, OP_CP, OP_SUB, OP_ADC };
static const uint8_t OPS2[4] = { OP_AND, OP_EOR, OP_OR, OP_MOV };
static const uint8_t OPSF[4] = { OP_BLD, OP_BST, OP_SBRC, OP_SBRS };

typedef struct {
    uint8_t  op;
    uint8_t  a;
    uint16_t b;
} dop_t;

static dop_t decode(uint16_t w, uint16_t w2)
{
    dop_t o = { OP_NOP, 0, 0 };
    uint8_t d5 = (w >> 4) & 0x1F;
    uint8_t r5 = (w & 0x0F) | ((w >> 5) & 0x10);
    uint8_t d16 = 16 + ((w >> 4) & 0x0F);
    uint8_t k8 = ((w >> 4) & 0xF0) | (w & 0x0F);

    switch (w >> 12) {
    case 0x0:
        switch ((w >> 10) & 3) {
        case 0:
            switch ((w >> 8) & 3) {
            case 0: return o;                                        /* NOP */
            case 1: o.op = OP_MOVW; o.a = ((w >> 4) & 0xF) * 2; o.b = (w & 0xF) * 2; return o;
            case 2: o.op = OP_MULS; o.a = d16; o.b = 16 + (w & 0xF); return o;
            default:
                o.a = 16 + ((w >> 4) & 7);
                o.b = 16 + (w & 7);
                switch (w & 0x88) {
                case 0x00: o.op = OP_MULSU; break;
                case 0x08: o.op = OP_FMUL; break;
                case 0x80: o.op = OP_FMULS; break;
                default: o.op = OP_FMULSU; break;
                }
                return o;
            }
        case 1: o.op = OP_CPC; break;
        case 2: o.op = OP_SBC; break;
        default: o.op = OP_ADD; break;
        }
        o.a = d5; o.b = r5;
        return o;
    case 0x1:
        o.op = OPS1[(w >> 10) & 3]; o.a = d5; o.b = r5;
        return o;
    case 0x2:
        o.op = OPS2[(w >> 10) & 3]; o.a = d5; o.b = r5;
        return o;
    case 0x3: o.op = OP_CPI; o.a = d16; o.b = k8; return o;
    case 0x4: o.op = OP_SBCI; o.a = d16; o.b = k8; return o;
    case 0x5: o.op = OP_SUBI; o.a = d16; o.b = k8; return o;
    case 0x6: o.op = OP_ORI; o.a = d16; o.b = k8; return o;
    case 0x7: o.op = OP_ANDI; o.a = d16; o.b = k8; return o;
    case 0x8:
    case 0xA: {
        uint8_t q = (w & 7) | ((w >> 7) & 0x18) | ((w >> 8) & 0x20);
        bool store = (w >> 9) & 1, y = (w >> 3) & 1;
        o.op = store ? (y ? OP_STDY : OP_STDZ) : (y ? OP_LDDY : OP_LDDZ);
        o.a = d5; o.b = q;
        return o;
    }
    case 0x9:
        switch ((w >> 8) & 0xF) {
        case 0x0: case 0x1:
            o.a = d5;
            switch (w & 0xF) {
            case 0x0: o.op = OP_LDS; o.b = w2; break;
            case 0x1: o.op = OP_LDZP; break;
            case 0x2: o.op = OP_LDMZ; break;
            case 0x4: case 0x6: o.op = OP_LPMZ; break;      /* ELPM: no RAMPZ on a 32U4 */
            case 0x5: case 0x7: o.op = OP_LPMZP; break;
            case 0x9: o.op = OP_LDYP; break;
            case 0xA: o.op = OP_LDMY; break;
            case 0xC: o.op = OP_LDX; break;
            case 0xD: o.op = OP_LDXP; break;
            case 0xE: o.op = OP_LDMX; break;
            case 0xF: o.op = OP_POP; break;
            default: o.op = OP_NOP; break;
            }
            return o;
        case 0x2: case 0x3:
            o.a = d5;
            switch (w & 0xF) {
            case 0x0: o.op = OP_STS; o.b = w2; break;
            case 0x1: o.op = OP_STZP; break;
            case 0x2: o.op = OP_STMZ; break;
            case 0x9: o.op = OP_STYP; break;
            case 0xA: o.op = OP_STMY; break;
            case 0xC: o.op = OP_STX; break;
            case 0xD: o.op = OP_STXP; break;
            case 0xE: o.op = OP_STMX; break;
            case 0xF: o.op = OP_PUSH; break;
            default: o.op = OP_NOP; break;
            }
            return o;
        case 0x4: case 0x5:
            o.a = d5;
            switch (w & 0xF) {
            case 0x0: o.op = OP_COM; return o;
            case 0x1: o.op = OP_NEG; return o;
            case 0x2: o.op = OP_SWAP; return o;
            case 0x3: o.op = OP_INC; return o;
            case 0x5: o.op = OP_ASR; return o;
            case 0x6: o.op = OP_LSR; return o;
            case 0x7: o.op = OP_ROR; return o;
            case 0xA: o.op = OP_DEC; return o;
            case 0xC: case 0xD:
                o.op = OP_JMP; o.b = w2; return o;
            case 0xE: case 0xF:
                o.op = OP_CALL; o.b = w2; return o;
            case 0x8:
                o.a = 0;
                if ((w & 0xFF0F) == 0x9408) {
                    uint8_t s = (w >> 4) & 7;
                    if (w & 0x80) { o.op = OP_BCLR; o.a = s; }
                    else { o.op = s == 7 ? OP_SEI : OP_BSET; o.a = s; }
                    return o;
                }
                switch (w) {
                case 0x9508: o.op = OP_RET; break;
                case 0x9518: o.op = OP_RETI; break;
                case 0x9588: o.op = OP_SLEEP; break;
                case 0x95A8: o.op = OP_WDR; break;
                case 0x95C8: case 0x95D8: o.op = OP_LPM0; break;
                default: o.op = OP_NOP; break;             /* BREAK, SPM */
                }
                return o;
            case 0x9:
                o.a = 0;
                if (w == 0x9409 || w == 0x9419) o.op = OP_IJMP;
                else if (w == 0x9509 || w == 0x9519) o.op = OP_ICALL;
                return o;
            default: return o;
            }
        case 0x6: case 0x7:
            o.op = (w & 0x100) ? OP_SBIW : OP_ADIW;
            o.a = 24 + ((w >> 4) & 3) * 2;
            o.b = (w & 0xF) | ((w >> 2) & 0x30);
            return o;
        case 0x8: o.op = OP_CBI; o.a = (w >> 3) & 0x1F; o.b = w & 7; return o;
        case 0x9: o.op = OP_SBIC; o.a = (w >> 3) & 0x1F; o.b = w & 7; return o;
        case 0xA: o.op = OP_SBI; o.a = (w >> 3) & 0x1F; o.b = w & 7; return o;
        case 0xB: o.op = OP_SBIS; o.a = (w >> 3) & 0x1F; o.b = w & 7; return o;
        default: o.op = OP_MUL; o.a = d5; o.b = r5; return o;
        }
    case 0xB:
        o.op = (w & 0x800) ? OP_OUT : OP_IN;
        o.a = d5;
        o.b = (w & 0xF) | ((w >> 5) & 0x30);
        return o;
    case 0xC:
    case 0xD: {
        int16_t k = (int16_t)(w << 4) >> 4;
        o.op = (w & 0x1000) ? OP_RCALL : OP_RJMP;
        o.b = (uint16_t)k;
        return o;
    }
    case 0xE: o.op = OP_LDI; o.a = d16; o.b = k8; return o;
    default: {
        if (w < 0xF800) {
            int16_t k = (int16_t)(w << 6) >> 9;
            o.op = (w & 0x400) ? OP_BRBC : OP_BRBS;
            o.a = w & 7;
            o.b = (uint16_t)k;
            return o;
        }
        if (w & 8) return o;
        o.op = OPSF[(w >> 9) & 3];
        o.a = d5;
        o.b = w & 7;
        return o;
    }
    }
}

static void decode_all(ab_mach_t *m);

/* ---------------------------------------------------------------------------
 * The speaker
 * ------------------------------------------------------------------------ */

/* Integrates the speaker's level up to cycle t into samples. */
static void audio_to(ab_mach_t *m, uint64_t t)
{
    if (t <= m->a_last) return;
    while (m->a_last < t) {
        uint64_t end = (m->a_last | ((1u << AB_AUDIO_SHIFT) - 1)) + 1;
        uint64_t seg = end < t ? end : t;
        m->a_acc += m->a_level * (int32_t)(seg - m->a_last);
        m->a_last = seg;
        if (seg == end) {
            int32_t s = m->a_acc >> AB_AUDIO_SHIFT;     /* -256..256 */
            m->a_acc = 0;
            if (m->audio_n < AB_AUDIO_MAX) m->k->audio[m->audio_n++] = (int16_t)(s * 120);
        }
    }
}

/* ---------------------------------------------------------------------------
 * Timers
 *
 * One model serves the four: a counter that runs over 'L' phases (single
 * slope 0..TOP, or up and down), events at some phases (a compare value,
 * TOP or BOTTOM), and a clock that is the CPU's divided by the prescaler
 * (or the PLL's, for timer 4). Ticks are counted in fractions so nothing
 * drifts: ticks = (cycles * num + frac) / D.
 * ------------------------------------------------------------------------ */
typedef struct {
    uint32_t num, D;        /* ticks per cycle = num / D; D = 0: stopped    */
    uint16_t top;
    uint32_t L;             /* phases in a period                           */
    bool     dual;
    bool     pwm;
    int      tov;           /* phase TOV is set at, -1 never                */
    int      n;             /* compares                                     */
    uint16_t cmp[3];
    uint8_t  cflag[3];      /* their TIFR bits                              */
    uint8_t  tovflag;
    uint8_t  tifr, timsk;
    int      edge;          /* compare index whose output pin matters (the speaker), -1 */
    uint8_t  com;           /* that output's COM bits                       */
} tcfg_t;

static uint16_t rd16(const ab_mach_t *m, uint16_t a) { return m->data[a] | (uint16_t)m->data[a + 1] << 8; }

static const uint16_t PRESC[8] = { 0, 1, 8, 64, 256, 1024, 0, 0 };

static ab_timer_t *tmr(ab_mach_t *m, int id)
{
    switch (id) {
    case 0: return &m->t0;
    case 1: return &m->t1;
    case 3: return &m->t3;
    default: return &m->t4;
    }
}

static void tmr_cfg(const ab_mach_t *m, int id, tcfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->num = 1;
    c->edge = -1;
    if (id == 0) {
        uint8_t a = m->data[TCCR0A], b = m->data[TCCR0B];
        int wgm = (a & 3) | ((b >> 1) & 4);
        c->D = PRESC[b & 7];
        c->tifr = TIFR0;
        c->timsk = TIMSK0;
        uint16_t top = 0xFF;
        c->tov = 0;
        switch (wgm) {
        case 1: c->dual = true; c->pwm = true; break;
        case 2: top = m->data[OCR0A]; c->tov = top == 0xFF ? 0 : -1; break;
        case 3: c->pwm = true; c->tov = 1; break;            /* at TOP, fixed below */
        case 5: top = m->data[OCR0A]; c->dual = true; c->pwm = true; break;
        case 7: top = m->data[OCR0A]; c->pwm = true; c->tov = 1; break;
        default: break;
        }
        c->top = top;
        c->n = 2;
        c->cmp[0] = m->data[OCR0A]; c->cflag[0] = 0x02;
        c->cmp[1] = m->data[OCR0B]; c->cflag[1] = 0x04;
    } else if (id == 1 || id == 3) {
        uint16_t base = id == 1 ? TCCR1A : TCCR3A;
        uint8_t a = m->data[base], b = m->data[base + 1];
        int wgm = (a & 3) | ((b >> 1) & 0x0C);
        c->D = PRESC[b & 7];
        c->tifr = id == 1 ? TIFR1 : TIFR3;
        c->timsk = id == 1 ? TIMSK1 : TIMSK3;
        uint16_t icr = rd16(m, base + 6), ocra = rd16(m, base + 8);
        uint16_t top = 0xFFFF;
        c->tov = 0;
        switch (wgm) {
        case 1: top = 0xFF; c->dual = true; c->pwm = true; break;
        case 2: top = 0x1FF; c->dual = true; c->pwm = true; break;
        case 3: top = 0x3FF; c->dual = true; c->pwm = true; break;
        case 4: top = ocra; c->tov = top == 0xFFFF ? 0 : -1; break;
        case 5: top = 0xFF; c->pwm = true; c->tov = 1; break;
        case 6: top = 0x1FF; c->pwm = true; c->tov = 1; break;
        case 7: top = 0x3FF; c->pwm = true; c->tov = 1; break;
        case 8: case 10: top = icr; c->dual = true; c->pwm = true; break;
        case 9: case 11: top = ocra; c->dual = true; c->pwm = true; break;
        case 12: top = icr; c->tov = top == 0xFFFF ? 0 : -1; break;
        case 14: top = icr; c->pwm = true; c->tov = 1; break;
        case 15: top = ocra; c->pwm = true; c->tov = 1; break;
        default: break;
        }
        c->top = top;
        c->n = 3;
        for (int i = 0; i < 3; i++) {
            c->cmp[i] = rd16(m, base + 8 + 2 * i);
            c->cflag[i] = (uint8_t)(0x02 << i);
        }
        if (id == 3) {
            c->com = (a >> 6) & 3;
            if (c->com && !c->pwm) c->edge = 0;            /* OC3A: PC6, the speaker */
        }
    } else {
        uint8_t a = m->data[TCCR4A], b = m->data[TCCR4B], cc = m->data[TCCR4C], d = m->data[TCCR4D];
        int cs = b & 0x0F;
        c->D = cs ? 1u << (cs - 1) : 0;
        /* the PLL as timer 4's clock (PLLTM), 48 or 96 MHz before its divider */
        uint8_t pf = m->data[PLLFRQ];
        int tm = (pf >> 4) & 3;
        if (tm && (m->data[PLLCSR] & 1)) {
            uint32_t pll = (pf & 0x0F) >= 0x0A ? 96 : 48;   /* MHz */
            /* rate = pll / {1, 1.5, 2} / 16 MHz, as num / D */
            c->num = pll * 2;
            c->D *= 16u * (tm == 1 ? 2 : tm == 2 ? 3 : 4);
        }
        c->tifr = TIFR4;
        c->timsk = TIMSK4;
        bool pwm = (a & 0x03) || (cc & 0x01);
        c->pwm = pwm;
        c->top = m->t4.ocr_buf[2] & 0x3FF;
        c->dual = pwm && (d & 3) == 1;
        c->tov = c->dual ? 0 : (pwm ? 1 : 0);
        c->n = 3;
        c->cmp[0] = m->t4.ocr_buf[0] & 0x3FF; c->cflag[0] = 0x40;
        c->cmp[1] = m->t4.ocr_buf[1] & 0x3FF; c->cflag[1] = 0x20;
        c->cmp[2] = m->t4.ocr_buf[3] & 0x3FF; c->cflag[2] = 0x80;
        c->com = (a >> 6) & 3;
        if (c->com && !pwm) c->edge = 0;                   /* OC4A: PC7 */
    }
    c->tovflag = 0x01;
    if (id == 4) c->tovflag = 0x04;
    if (c->dual && c->top == 0) c->dual = false;
    c->L = c->dual ? 2u * c->top : (uint32_t)c->top + 1;
    if (c->tov == 1) c->tov = c->top;                      /* fast PWM: at TOP */
}

static uint32_t phase_of(const ab_timer_t *t, const tcfg_t *c)
{
    uint32_t v = t->tcnt;
    if (v > c->top) return (uint32_t)-1;                   /* above TOP: counts up to MAX first */
    if (c->dual && t->dir < 0 && v != 0) return c->L - v;
    return v;
}

/* The phases a period has events at; returns how many. */
static int event_phases(const tcfg_t *c, uint32_t *ph, uint8_t *what)
{
    int k = 0;
    for (int i = 0; i < c->n; i++) {
        uint32_t x = c->cmp[i];
        if (x > c->top) continue;
        ph[k] = x; what[k++] = (uint8_t)i;
        if (c->dual && x != 0 && x != c->top) { ph[k] = c->L - x; what[k++] = (uint8_t)i; }
    }
    if (c->tov >= 0) { ph[k] = (uint32_t)c->tov % c->L; what[k++] = 0xFF; }
    return k;
}

static uint32_t dist(uint32_t from, uint32_t to, uint32_t L)
{
    return (uint32_t)(((uint64_t)to + L - from - 1) % L) + 1;
}

static int32_t speaker_level(const ab_mach_t *m);

/* An edge on the speaker's compare output, at cycle t. */
static void tmr_edge(ab_mach_t *m, ab_timer_t *t, const tcfg_t *c, uint64_t when)
{
    audio_to(m, when);
    switch (c->com) {
    case 1: t->oc ^= 1; break;
    case 2: t->oc &= ~1; break;
    default: t->oc |= 1; break;
    }
    m->a_level = speaker_level(m);
}

/* Brings timer 'id' up to cycle 'now': its counter, its flags, the edges. */
static void tmr_sync(ab_mach_t *m, int id, uint64_t now)
{
    ab_timer_t *t = tmr(m, id);
    if (now <= t->last) return;
    tcfg_t c;
    tmr_cfg(m, id, &c);
    if (!c.D) {
        t->last = now;
        t->tick = 0;
        return;
    }
    uint64_t acc = (now - t->last) * c.num + t->tick;
    uint64_t n = acc / c.D;
    uint64_t frac0 = t->tick;
    uint64_t start = t->last;
    uint64_t done = 0;                                     /* ticks consumed so far */
    t->tick = acc % c.D;
    t->last = now;
    if (!n) return;

    /* a counter above TOP (TOP lowered under it) runs to MAX and wraps */
    uint32_t max = id == 0 ? 0xFF : id == 4 ? 0x3FF : 0xFFFF;
    if (t->tcnt > c.top) {
        uint64_t to_wrap = (uint64_t)max - t->tcnt + 1;
        if (n < to_wrap) { t->tcnt = (uint16_t)(t->tcnt + n); return; }
        n -= to_wrap;
        done += to_wrap;
        t->tcnt = 0;
        t->dir = 1;
        if (c.tov == 0) m->data[c.tifr] |= c.tovflag;
    }

    uint32_t ph[8];
    uint8_t what[8];
    int k = event_phases(&c, ph, what);
    uint32_t p = phase_of(t, &c);

    /* nothing that needs its moment: whole periods just set the flags */
    if (c.edge < 0 && n > c.L) {
        for (int i = 0; i < k; i++) m->data[c.tifr] |= what[i] == 0xFF ? c.tovflag : c.cflag[what[i]];
        uint64_t whole = (n - 1) / c.L * c.L;
        n -= whole;
        done += whole;
    }
    int guard = 4096;
    while (n > 0 && k > 0 && guard-- > 0) {
        uint32_t best = UINT32_MAX;
        for (int i = 0; i < k; i++) {
            uint32_t dd = dist(p, ph[i], c.L);
            if (dd < best) best = dd;
        }
        if (best > n) break;
        p = (uint32_t)(((uint64_t)p + best) % c.L);
        n -= best;
        done += best;
        for (int i = 0; i < k; i++) {
            if (ph[i] != p) continue;
            if (what[i] == 0xFF) {
                m->data[c.tifr] |= c.tovflag;
            } else {
                m->data[c.tifr] |= c.cflag[what[i]];
                if (what[i] == c.edge) {
                    uint64_t need = done * c.D;
                    uint64_t when = start + (need > frac0 ? (need - frac0 + c.num - 1) / c.num : 0);
                    if (when > now) when = now;
                    tmr_edge(m, t, &c, when);
                }
            }
        }
    }
    p = (uint32_t)(((uint64_t)p + n) % c.L);
    if (c.dual) {
        if (p <= c.top) { t->tcnt = (uint16_t)p; t->dir = (p == c.top) ? -1 : 1; }
        else { t->tcnt = (uint16_t)(c.L - p); t->dir = -1; }
    } else {
        t->tcnt = (uint16_t)p;
        t->dir = 1;
    }
}

/* The cycle of timer 'id''s next event worth stopping for: an interrupt
 * enabled whose flag is clear, or the speaker's compare output. */
static uint64_t tmr_next(ab_mach_t *m, int id)
{
    ab_timer_t *t = tmr(m, id);
    tcfg_t c;
    tmr_cfg(m, id, &c);
    if (!c.D) return NEVER;
    uint8_t want = m->data[c.timsk] & ~m->data[c.tifr];
    uint32_t ph[8];
    uint8_t what[8];
    int k = event_phases(&c, ph, what);
    uint32_t p = phase_of(t, &c);
    uint64_t pre = 0;
    if (p == (uint32_t)-1) {
        uint32_t max = id == 0 ? 0xFF : id == 4 ? 0x3FF : 0xFFFF;
        pre = (uint64_t)max - t->tcnt + 1;
        p = 0;
    }
    uint64_t best = NEVER;
    if (pre && c.tov == 0 && (want & c.tovflag)) best = pre;
    for (int i = 0; i < k; i++) {
        bool interesting;
        if (what[i] == 0xFF) interesting = want & c.tovflag;
        else interesting = (want & c.cflag[what[i]]) || what[i] == c.edge;
        if (!interesting) continue;
        uint64_t dd = pre + dist(p, ph[i], c.L);
        if (dd < best) best = dd;
    }
    if (best == NEVER) return NEVER;
    /* tick 'best' from t->last happens at the first cycle where
     * (cycles * num + tick) / D >= best */
    uint64_t need = best * c.D;
    uint64_t cyc = need > t->tick ? (need - t->tick + c.num - 1) / c.num : 0;
    return t->last + cyc;
}

static void tmr_sync_all(ab_mach_t *m)
{
    tmr_sync(m, 0, m->cycle);
    tmr_sync(m, 1, m->cycle);
    tmr_sync(m, 3, m->cycle);
    tmr_sync(m, 4, m->cycle);
}

/* The duty of a PWM output, 0..256, for the speaker. */
static int32_t pwm_duty(const ab_mach_t *m, int id)
{
    tcfg_t c;
    tmr_cfg(m, id, &c);
    uint32_t top = c.top ? c.top : 1;
    uint32_t ocr = c.cmp[0];
    int32_t duty = ocr >= top ? 256 : (int32_t)(ocr * 256 / (top + (c.dual ? 0 : 1)));
    if (c.com == 3) duty = 256 - duty;
    return duty;
}

/* PC6 minus PC7, -256..256: what the piezo between them sees. */
static int32_t speaker_level(const ab_mach_t *m)
{
    uint8_t ddr = m->data[DDRC], port = m->data[PORTC];
    int32_t l6 = 0, l7 = 0;
    uint8_t com3 = (m->data[TCCR3A] >> 6) & 3;
    uint8_t com4 = (m->data[TCCR4A] >> 6) & 3;
    bool pwm4 = (m->data[TCCR4A] & 0x02) != 0;
    if (ddr & 0x40) {
        if (com3) {
            tcfg_t c;
            tmr_cfg(m, 3, &c);
            l6 = c.pwm ? pwm_duty(m, 3) : (m->t3.oc & 1) * 256;
        } else if (pwm4 && com4 == 1) {
            l6 = 256 - pwm_duty(m, 4);
        } else {
            l6 = (port & 0x40) ? 256 : 0;
        }
    }
    if (ddr & 0x80) {
        if (com4) l7 = pwm4 ? pwm_duty(m, 4) : (m->t4.oc & 1) * 256;
        else l7 = (port & 0x80) ? 256 : 0;
    }
    return l6 - l7;
}

static void audio_mark(ab_mach_t *m)
{
    int32_t l = speaker_level(m);
    if (l != m->a_level) {
        audio_to(m, m->cycle);
        m->a_level = l;
    }
}

/* ---------------------------------------------------------------------------
 * The display (SSD1306)
 * ------------------------------------------------------------------------ */
static void oled_reset(ab_mach_t *m)
{
    m->cmd_n = m->cmd_need = 0;
    m->col = m->col_lo = 0;
    m->col_hi = 127;
    m->page = m->page_lo = 0;
    m->page_hi = 7;
    m->addr_mode = 2;
    m->contrast = 0x7F;
    m->disp_on = false;
    m->invert = m->all_on = m->seg_remap = m->com_flip = false;
    m->start_line = m->disp_offset = 0;
    m->mux = 63;
}

static int oled_args(uint8_t c)
{
    switch (c) {
    case 0x81: case 0x20: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB:
    case 0x8D: case 0xAD: case 0xD6:
        return 1;
    case 0x21: case 0x22: case 0xA3:
        return 2;
    case 0x29: case 0x2A:
        return 5;
    case 0x26: case 0x27:
        return 6;
    default:
        return 0;
    }
}

static void oled_command(ab_mach_t *m)
{
    uint8_t c = m->cmd[0];
    if (c < 0x10) { m->col = (m->col & 0xF0) | c; return; }
    if (c < 0x20) { m->col = (uint8_t)((m->col & 0x0F) | ((c & 7) << 4)); return; }
    if (c >= 0x40 && c < 0x80) { m->start_line = c & 63; return; }
    if (c >= 0xB0 && c < 0xB8) { m->page = c & 7; return; }
    switch (c) {
    case 0x81: m->contrast = m->cmd[1]; break;
    case 0x20: m->addr_mode = m->cmd[1] & 3; if (m->addr_mode == 3) m->addr_mode = 2; break;
    case 0x21:
        m->col_lo = m->cmd[1] & 127;
        m->col_hi = m->cmd[2] & 127;
        m->col = m->col_lo;
        break;
    case 0x22:
        m->page_lo = m->cmd[1] & 7;
        m->page_hi = m->cmd[2] & 7;
        m->page = m->page_lo;
        break;
    case 0xA0: m->seg_remap = false; break;
    case 0xA1: m->seg_remap = true; break;
    case 0xA4: m->all_on = false; break;
    case 0xA5: m->all_on = true; break;
    case 0xA6: m->invert = false; break;
    case 0xA7: m->invert = true; break;
    case 0xA8: m->mux = m->cmd[1] & 63; break;
    case 0xAE: m->disp_on = false; break;
    case 0xAF: m->disp_on = true; break;
    case 0xC0: m->com_flip = false; break;
    case 0xC8: m->com_flip = true; break;
    case 0xD3: m->disp_offset = m->cmd[1] & 63; break;
    default: break;                                         /* timing, charge pump, scrolling */
    }
}

static void oled_frame_done(ab_mach_t *m)
{
    m->frames_done++;
    memcpy(m->k->fr[m->fr_head], m->k->gddram, sizeof m->k->gddram);
    m->fr_head = (m->fr_head + 1) & 3;
    if (m->fr_n < 4) m->fr_n++;
}

static void oled_byte(ab_mach_t *m, uint8_t v, bool data)
{
    if (!data) {
        if (m->cmd_n == 0) {
            m->cmd[0] = v;
            m->cmd_need = (uint8_t)oled_args(v);
            m->cmd_n = 1;
        } else if (m->cmd_n < sizeof m->cmd) {
            m->cmd[m->cmd_n++] = v;
        }
        if (m->cmd_n > m->cmd_need) {
            oled_command(m);
            m->cmd_n = 0;
        }
        return;
    }
    m->data_bytes++;
    m->k->gddram[(m->page & 7) * AB_W + (m->col & 127)] = v;
    switch (m->addr_mode) {
    case 0:
        if (m->col >= m->col_hi) {
            m->col = m->col_lo;
            if (m->page >= m->page_hi) { m->page = m->page_lo; oled_frame_done(m); }
            else m->page++;
        } else {
            m->col++;
        }
        break;
    case 1:
        if (m->page >= m->page_hi) {
            m->page = m->page_lo;
            if (m->col >= m->col_hi) { m->col = m->col_lo; oled_frame_done(m); }
            else m->col++;
        } else {
            m->page++;
        }
        break;
    default:
        m->col = m->col >= 127 ? 0 : m->col + 1;
        break;
    }
}

/* ---------------------------------------------------------------------------
 * The FX flash (W25Q128, 16 MB)
 * ------------------------------------------------------------------------ */
#define FX_CHIP (16u * 1024 * 1024)

static uint8_t fx_byte(ab_mach_t *m, uint8_t v)
{
    uint8_t out = 0xFF;
    if (m->fx_n == 0) {
        m->fx_cmd = v;
        m->fx_n = 1;
        m->fx_addr = 0;
        switch (v) {
        case 0x06: m->fx_wel = true; break;
        case 0x04: m->fx_wel = false; break;
        default: break;
        }
        return out;
    }
    uint8_t n = m->fx_n;
    if (m->fx_n < 255) m->fx_n++;
    switch (m->fx_cmd) {
    case 0x03:                                  /* read */
    case 0x0B:                                  /* fast read: one dummy byte */
    case 0x02:                                  /* page program */
    case 0x20: {                                /* sector erase */
        if (n <= 3) {
            m->fx_addr = (m->fx_addr << 8) | v;
            if (n == 3 && m->fx_cmd == 0x20 && m->fx_wel && m->fx) {
                uint32_t a = (m->fx_addr & (FX_CHIP - 1) & ~4095u);
                if (a >= m->fx_base && a - m->fx_base < m->fx_size) {
                    uint32_t off = a - m->fx_base;
                    uint32_t len = m->fx_size - off < 4096 ? m->fx_size - off : 4096;
                    memset(m->fx + off, 0xFF, len);
                    m->fx_dirty = true;
                }
            }
            return out;
        }
        if (m->fx_cmd == 0x0B && n == 4) return out;
        uint32_t a = m->fx_addr & (FX_CHIP - 1);
        bool in = m->fx && a >= m->fx_base && a - m->fx_base < m->fx_size;
        if (m->fx_cmd == 0x02) {
            if (m->fx_wel && in) {
                m->fx[a - m->fx_base] &= v;
                m->fx_dirty = true;
            }
            m->fx_addr = (m->fx_addr & ~0xFFu) | ((m->fx_addr + 1) & 0xFF);   /* wraps in the page */
        } else {
            out = in ? m->fx[a - m->fx_base] : 0xFF;
            m->fx_addr++;
        }
        return out;
    }
    case 0x9F: {                                /* JEDEC id */
        static const uint8_t id[3] = { 0xEF, 0x40, 0x18 };
        return n <= 3 ? id[n - 1] : 0xFF;
    }
    case 0x05:                                  /* status: never busy */
        return 0x00 | (m->fx_wel ? 0x02 : 0);
    default:
        return out;
    }
}

/* ---------------------------------------------------------------------------
 * SPI: a byte to whoever is selected
 * ------------------------------------------------------------------------ */
static void portd_changed(ab_mach_t *m, uint8_t old)
{
    uint8_t now = m->data[PORTD] | ~m->data[DDRD];
    /* the display's reset (PD7) going low */
    if ((old & 0x80) && !(now & 0x80)) oled_reset(m);
    /* the FX chip select rising ends its command */
    if (m->fx_cs_bit) {
        bool sel = !(now & m->fx_cs_bit);
        if (!sel && m->fx_sel) m->fx_n = 0;
        if (sel && !m->fx_sel) m->fx_n = 0;
        m->fx_sel = sel;
    }
}

static void spi_write(ab_mach_t *m, uint8_t v)
{
    uint8_t spcr = m->data[SPCR];
    if (!(spcr & 0x40)) return;                     /* SPI off */
    uint8_t pd = m->data[PORTD] | ~m->data[DDRD];
    m->spi_in = 0xFF;
    if (!(pd & 0x40)) oled_byte(m, v, (pd & 0x10) != 0);
    if (m->fx && m->fx_cs_bit && !(pd & m->fx_cs_bit)) {
        m->fx_sel = true;
        m->spi_in = fx_byte(m, v);
    }
    static const uint8_t DIV[4] = { 4, 16, 64, 128 };
    uint32_t div = DIV[spcr & 3];
    if (m->data[SPSR] & 1) div /= 2;
    m->data[SPSR] &= ~0xC0;
    m->spi_busy = true;
    m->spi_done = m->cycle + 8 * div;
    if (spcr & 0x80) DIRTY(m);                      /* its interrupt is due then */
}

static void spi_check(ab_mach_t *m)
{
    if (m->spi_busy && m->cycle >= m->spi_done) {
        m->spi_busy = false;
        m->data[SPSR] |= 0x80;
    }
}

/* ---------------------------------------------------------------------------
 * EEPROM, ADC, watchdog
 * ------------------------------------------------------------------------ */
static void ee_write_cr(ab_mach_t *m, uint8_t v)
{
    uint16_t addr = (m->data[EEARL] | (uint16_t)m->data[EEARH] << 8) & (AB_EEPROM_BYTES - 1);
    uint8_t mode = (v >> 4) & 3;
    m->data[EECR] = (m->data[EECR] & ~0x38) | (v & 0x38);
    if (v & 0x04) m->ee_mpe_until = m->cycle + 4;
    if ((v & 0x02) && m->cycle <= m->ee_mpe_until && m->cycle >= m->ee_busy_until) {
        uint8_t old = m->k->eeprom[addr], d = m->data[EEDR];
        uint8_t nv = mode == 1 ? 0xFF : mode == 2 ? (uint8_t)(old & d) : d;
        if (nv != old) {
            m->k->eeprom[addr] = nv;
            m->eeprom_dirty = true;
        }
        m->ee_busy_until = m->cycle + (mode == 0 ? 54400 : 28800);  /* 3.4 / 1.8 ms */
        m->ee_mpe_until = 0;
    }
    if (v & 0x01) m->data[EEDR] = m->k->eeprom[addr];
}

static uint32_t rng(ab_mach_t *m)
{
    uint32_t x = m->rng ? m->rng : 0x1234567u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m->rng = x;
    return x;
}

static void adc_check(ab_mach_t *m)
{
    if (!m->adc_busy || m->cycle < m->adc_done) return;
    m->adc_busy = false;
    uint16_t v = (uint16_t)(rng(m) & 0x3FF);
    if (m->data[ADMUX] & 0x20) v <<= 6;
    m->data[ADCL] = (uint8_t)v;
    m->data[ADCH] = (uint8_t)(v >> 8);
    m->data[ADCSRA] = (m->data[ADCSRA] & ~0x40) | 0x10;
}

static void wdt_arm(ab_mach_t *m)
{
    uint8_t w = m->data[WDTCSR];
    if (!(w & 0x48)) { m->wdt_due = 0; return; }
    int p = (w & 7) | ((w >> 2) & 8);
    if (p > 9) p = 9;
    m->wdt_due = m->cycle + (256000ull << p);
}

static void wdt_check(ab_mach_t *m)
{
    if (!m->wdt_due || m->cycle < m->wdt_due) return;
    uint8_t w = m->data[WDTCSR];
    if (w & 0x40) {
        m->data[WDTCSR] |= 0x80;
        wdt_arm(m);
    } else if (w & 0x08) {
        bool dirty = m->eeprom_dirty;
        ab_reset(m);
        m->eeprom_dirty = dirty;
        m->data[MCUSR] |= 0x08;
    }
}

/* ---------------------------------------------------------------------------
 * The I/O registers
 * ------------------------------------------------------------------------ */
static uint8_t pin_read(ab_mach_t *m, int port)
{
    uint16_t base = (uint16_t)(PINB + port * 3);
    uint8_t ddr = m->data[base + 1], out = m->data[base + 2];
    uint8_t v = out;                                /* pulled up or driven, as the port says */
    uint8_t low = 0;
    uint8_t b = m->buttons;
    switch (port) {
    case 0: if (b & AB_BTN_B) low |= 0x10; break;
    case 3: if (b & AB_BTN_A) low |= 0x40; break;
    case 4:
        if (b & AB_BTN_UP) low |= 0x80;
        if (b & AB_BTN_RIGHT) low |= 0x40;
        if (b & AB_BTN_LEFT) low |= 0x20;
        if (b & AB_BTN_DOWN) low |= 0x10;
        break;
    default: break;
    }
    v &= ~(low & ~ddr);
    return v;
}

static int timer_of(uint16_t a)
{
    if (a == TCNT0 || a == TCCR0A || a == TCCR0B || a == OCR0A || a == OCR0B) return 0;
    if (a >= TCCR1A && a <= OCR1CH) return 1;
    if (a >= TCCR3A && a <= OCR3CH) return 3;
    if ((a >= TCNT4 && a <= TCCR4E) || (a >= OCR4A && a <= OCR4D)) return 4;
    return -1;
}

static uint8_t io_read(ab_mach_t *m, uint16_t a)
{
    switch (a) {
    case PINB: return pin_read(m, 0);
    case PINC: return pin_read(m, 1);
    case PIND: return pin_read(m, 2);
    case PINE: return pin_read(m, 3);
    case PINF: return pin_read(m, 4);
    case SREG: return m->sreg;
    case SPL: return (uint8_t)m->sp;
    case SPH: return (uint8_t)(m->sp >> 8);
    case TIFR0: tmr_sync(m, 0, m->cycle); return m->data[a];
    case TIFR1: tmr_sync(m, 1, m->cycle); return m->data[a];
    case TIFR3: tmr_sync(m, 3, m->cycle); return m->data[a];
    case TIFR4: tmr_sync(m, 4, m->cycle); return m->data[a];
    case TCNT0: tmr_sync(m, 0, m->cycle); return (uint8_t)m->t0.tcnt;
    case TCNT1L: case TCNT3L: {
        ab_timer_t *t = a == TCNT1L ? &m->t1 : &m->t3;
        tmr_sync(m, a == TCNT1L ? 1 : 3, m->cycle);
        t->temp = (uint8_t)(t->tcnt >> 8);
        return (uint8_t)t->tcnt;
    }
    case TCNT1H: return m->t1.temp;
    case TCNT3H: return m->t3.temp;
    case ICR1L: m->t1.temp = m->data[ICR1H]; return m->data[a];
    case ICR3L: m->t3.temp = m->data[ICR3H]; return m->data[a];
    case ICR1H: return m->t1.temp;
    case ICR3H: return m->t3.temp;
    case TCNT4:
        tmr_sync(m, 4, m->cycle);
        m->data[TC4H] = (uint8_t)(m->t4.tcnt >> 8);
        return (uint8_t)m->t4.tcnt;
    case OCR4A: case OCR4B: case OCR4C: case OCR4D:
        return (uint8_t)m->t4.ocr_buf[a - OCR4A];
    case SPSR: spi_check(m); return m->data[a];
    case SPDR: m->data[SPSR] &= ~0x80; return m->spi_in;
    case EECR: {
        uint8_t v = m->data[EECR] & ~0x07;
        if (m->cycle < m->ee_busy_until) v |= 0x02;
        if (m->cycle <= m->ee_mpe_until) v |= 0x04;
        return v;
    }
    case ADCSRA: adc_check(m); return m->data[a];
    case ADCL: adc_check(m); return m->data[a];
    case ADCH: adc_check(m); return m->data[a];
    case PLLCSR: return m->data[a];
    case USBSTA: return m->data[a] & ~0x01;                  /* no VBUS: no cable */
    default: return m->data[a];
    }
}

static void tmr_write_cfg(ab_mach_t *m, int id)
{
    (void)id;
    DIRTY(m);
}

static void io_write(ab_mach_t *m, uint16_t a, uint8_t v)
{
    int tid = timer_of(a);
    if (tid >= 0) tmr_sync(m, tid, m->cycle);
    switch (a) {
    case PINB: case PINC: case PIND: case PINE: case PINF: {
        /* writing ones to PINx toggles the port */
        uint16_t port = a + 2;
        uint8_t old = m->data[port];
        m->data[port] ^= v;
        if (a == PINC) audio_mark(m);
        if (a == PIND) portd_changed(m, old | ~m->data[DDRD]);
        return;
    }
    case PORTC: case DDRC:
        m->data[a] = v;
        audio_mark(m);
        return;
    case PORTD: case DDRD: {
        uint8_t old = m->data[PORTD] | ~m->data[DDRD];
        m->data[a] = v;
        portd_changed(m, old);
        return;
    }
    case SREG: m->sreg = v; DIRTY(m); return;
    case SPL: m->sp = (m->sp & 0xFF00) | v; return;
    case SPH: m->sp = (uint16_t)((m->sp & 0x00FF) | (uint16_t)v << 8); return;
    case TIFR0: case TIFR1: case TIFR3: case TIFR4:
        m->data[a] &= ~v;                                   /* ones clear */
        DIRTY(m);
        return;
    case TIMSK0: case TIMSK1: case TIMSK3: case TIMSK4:
        m->data[a] = v;
        DIRTY(m);
        return;
    case TCNT0: m->t0.tcnt = v; DIRTY(m); return;
    case TCNT1H: m->t1.temp = v; return;
    case TCNT3H: m->t3.temp = v; return;
    case TCNT1L: m->t1.tcnt = (uint16_t)(v | m->t1.temp << 8); DIRTY(m); return;
    case TCNT3L: m->t3.tcnt = (uint16_t)(v | m->t3.temp << 8); DIRTY(m); return;
    case TCNT4:
        m->t4.tcnt = (uint16_t)(v | (m->data[TC4H] & 3) << 8);
        DIRTY(m);
        return;
    case OCR4A: case OCR4B: case OCR4C: case OCR4D:
        m->t4.ocr_buf[a - OCR4A] = (uint16_t)(v | (m->data[TC4H] & 3) << 8);
        m->data[a] = v;
        audio_mark(m);
        DIRTY(m);
        return;
    case TCCR0A: case TCCR0B: case OCR0A: case OCR0B:
        m->data[a] = v & (a == TCCR0B ? 0x0F : 0xFF);
        tmr_write_cfg(m, 0);
        return;
    case TCCR4A: case TCCR4B: case TCCR4C: case TCCR4D: case TCCR4E:
        m->data[a] = v;
        audio_mark(m);
        tmr_write_cfg(m, 4);
        return;
    case PLLFRQ:
        tmr_sync(m, 4, m->cycle);
        m->data[a] = v;
        DIRTY(m);
        return;
    case PLLCSR:
        tmr_sync(m, 4, m->cycle);
        m->data[a] = (v & 0x12) | ((v & 0x02) ? 0x01 : 0);  /* locks at once */
        DIRTY(m);
        return;
    case SPDR: spi_write(m, v); m->data[a] = v; return;
    case SPSR: m->data[a] = (m->data[a] & 0xC0) | (v & 0x01); return;
    case SPCR: m->data[a] = v; DIRTY(m); return;
    case EECR: ee_write_cr(m, v); DIRTY(m); return;
    case ADCSRA:
        adc_check(m);
        m->data[a] = (v & ~0x10) | (m->data[a] & 0x10 & ~v);   /* ADIF: ones clear */
        if ((v & 0xC0) == 0xC0 && !m->adc_busy) {
            uint32_t presc = 1u << (v & 7);
            if (presc < 2) presc = 2;
            m->adc_busy = true;
            m->adc_done = m->cycle + 13 * presc;
        }
        DIRTY(m);
        return;
    case WDTCSR:
        m->data[a] = (v & 0x6F) | (m->data[a] & 0x80 & ~v);
        wdt_arm(m);
        DIRTY(m);
        return;
    case SMCR: m->data[a] = v & 0x0F; return;
    case 0xCE:                                              /* UDR1 */
        if (m->uart) m->uart(m->uart_ctx, v);
        return;
    case UDINT: m->data[a] &= v; return;
    default:
        break;
    }
    if (tid == 1 || tid == 3) {
        uint16_t base = tid == 1 ? TCCR1A : TCCR3A;
        ab_timer_t *t = tid == 1 ? &m->t1 : &m->t3;
        uint16_t off = a - base;
        if (off >= 6 && off <= 13) {                        /* ICR, OCRA..C: 16 bits through TEMP */
            if (off & 1) { t->temp = v; return; }
            m->data[a] = v;
            m->data[a + 1] = t->temp;
        } else {
            m->data[a] = v;
        }
        if (tid == 3) audio_mark(m);
        tmr_write_cfg(m, tid);
        return;
    }
    m->data[a] = v;
}

/* ---------------------------------------------------------------------------
 * Interrupts
 * ------------------------------------------------------------------------ */
typedef struct {
    uint8_t vec;            /* the vector's number (1 = reset)              */
    uint8_t flag_reg, flag; /* TIFRx and its bit                            */
    uint8_t mask_reg, mask;
} irq_t;

static const irq_t IRQS[] = {
    { 18, TIFR1, 0x02, TIMSK1, 0x02 }, { 19, TIFR1, 0x04, TIMSK1, 0x04 }, { 20, TIFR1, 0x08, TIMSK1, 0x08 },
    { 21, TIFR1, 0x01, TIMSK1, 0x01 },
    { 22, TIFR0, 0x02, TIMSK0, 0x02 }, { 23, TIFR0, 0x04, TIMSK0, 0x04 }, { 24, TIFR0, 0x01, TIMSK0, 0x01 },
    { 25, SPSR, 0x80, SPCR, 0x80 },
    { 30, ADCSRA, 0x10, ADCSRA, 0x08 },
    { 33, TIFR3, 0x02, TIMSK3, 0x02 }, { 34, TIFR3, 0x04, TIMSK3, 0x04 }, { 35, TIFR3, 0x08, TIMSK3, 0x08 },
    { 36, TIFR3, 0x01, TIMSK3, 0x01 },
    { 39, TIFR4, 0x40, TIMSK4, 0x40 }, { 40, TIFR4, 0x20, TIMSK4, 0x20 }, { 41, TIFR4, 0x80, TIMSK4, 0x80 },
    { 42, TIFR4, 0x04, TIMSK4, 0x04 },
};

static void wr_data(ab_mach_t *m, uint16_t a, uint8_t v);

static void push16(ab_mach_t *m, uint16_t v)
{
    wr_data(m, m->sp, (uint8_t)v);
    m->sp--;
    wr_data(m, m->sp, (uint8_t)(v >> 8));
    m->sp--;
}

/* A call's push. One that lands on SREG's own address does not change it: so
 * did the original, and the tests compare with it (no program does this). */
static void push_ret(ab_mach_t *m, uint32_t v)
{
    uint8_t s = m->sreg;
    push16(m, (uint16_t)v);
    m->sreg = s;
}

static bool irq_take(ab_mach_t *m)
{
    int vec = 0;
    /* the watchdog's comes first (vector 13) */
    if ((m->data[WDTCSR] & 0xC0) == 0xC0) {
        vec = 13;
        m->data[WDTCSR] &= ~0x80;
        if (m->data[WDTCSR] & 0x08) m->data[WDTCSR] &= ~0x40;
    } else {
        for (size_t i = 0; i < sizeof IRQS / sizeof IRQS[0]; i++) {
            const irq_t *q = &IRQS[i];
            if ((m->data[q->flag_reg] & q->flag) && (m->data[q->mask_reg] & q->mask)) {
                vec = q->vec;
                m->data[q->flag_reg] &= ~q->flag;
                break;
            }
        }
        if (!vec && (m->data[EECR] & 0x08) && m->cycle >= m->ee_busy_until) vec = 31;
    }
    if (!vec) return false;
    push16(m, (uint16_t)m->pc);
    m->sreg &= ~SI;
    m->pc = (uint32_t)(vec - 1) * 2;
    m->cycle += m->sleeping ? 9 : 5;
    m->sleeping = false;
    m->n_irq++;
    m->dirty = true;                /* a flag went: the plan may have an event for it again */
    return true;
}

/* When the peripherals next need looking at. */
static void plan(ab_mach_t *m)
{
    uint64_t n = NEVER;
    for (int id = 0; id <= 4; id++) {
        if (id == 2) continue;
        uint64_t t = tmr_next(m, id);
        if (t < n) n = t;
    }
    if (m->spi_busy && (m->data[SPCR] & 0x80) && m->spi_done < n) n = m->spi_done;
    if (m->adc_busy && (m->data[ADCSRA] & 0x08) && m->adc_done < n) n = m->adc_done;
    if (m->wdt_due && m->wdt_due < n) n = m->wdt_due;
    if ((m->data[EECR] & 0x08) && m->ee_busy_until > m->cycle && m->ee_busy_until < n) n = m->ee_busy_until;
    if (n <= m->cycle) n = m->cycle + 1;
    m->next_event = n;
}

static void periph(ab_mach_t *m)
{
    tmr_sync_all(m);
    spi_check(m);
    adc_check(m);
    wdt_check(m);
    plan(m);
}

/* ---------------------------------------------------------------------------
 * Data space access from the interpreter
 * ------------------------------------------------------------------------ */
static void wr_data(ab_mach_t *m, uint16_t a, uint8_t v)
{
    if (a >= 0x100) {
        if (a < AB_RAM_END) m->data[a] = v;
        return;
    }
    if (a < 0x20) { m->data[a] = v; return; }
    io_write(m, a, v);
}

static inline uint8_t rd(ab_mach_t *m, uint16_t a)
{
    if (a >= 0x100) return a < AB_RAM_END ? m->data[a] : 0;
    if (a < 0x20) return m->data[a];
    return io_read(m, a);
}

/* ---------------------------------------------------------------------------
 * The interpreter, in two halves
 *
 *   step()  runs one instruction, any of them, straight from the flash and
 *           with SREG kept whole. It is short on tricks and long on cases:
 *           the I/O registers, SREG itself, sleep, interrupts on and off, a
 *           stack outside the RAM, the odd operations.
 *   exec()  runs everything else, which is almost everything: a predecoded
 *           table, handlers that do only their common case, and no call to
 *           any other function. What it will not do it hands to step().
 *
 * They are apart for the ESP32-S3 (P4OS's interpreter, which this comes
 * from, is one function): an Arduboy that never sleeps runs 11 million
 * instructions a second, which leaves this chip 20 cycles for each.
 *
 *  - Without calls inside, the interpreter's whole state fits the 14
 *    registers a windowed function has; with them GCC kept half of it on
 *    the stack.
 *  - A table entry is one 32-bit word (P4OS's is two): the handler's offset
 *    in 16-31, two operands in 8-15 and 0-7, or a displacement in 0-15.
 *    64 KB in PSRAM, sixteen instructions to a line of the data cache that
 *    LVGL, on the other core, is using too.
 *  - Register operands are offsets from the machine itself (its registers
 *    are at AB_DOFF), so there is one base pointer.
 *  - Pairs that always come together (16-bit adds, compares, loads) are one
 *    handler, and so are the loops a compiler writes to shift by a variable
 *    amount, 8 to 19 % of what the games run: decode_all() finds them. A
 *    program that jumps into the middle of a pair finds the second
 *    instruction's own entry there, and a pair the cycle budget would split
 *    goes to step(), so nothing is seen from outside.
 *  - It holds no literals and calls nothing, so its code can be copied to
 *    internal RAM as it is (ab_exec_code(); tools/check_exec.sh looks at
 *    the compiled .so for both things).
 *
 * SREG is lazy in exec(), in five values of which a handler sets what its
 * instruction does:
 *
 *   fc   C is bit 8                  (a sum or a difference, unmasked)
 *   fz   Z is fz == 0                (CPC, SBC and SBCI OR into it)
 *   fn   N is bit 7
 *   fv   S is bit 7 of fv ^ bit 8 of fn, and V is N ^ S
 *   fh   H is bit 4
 *
 * For a sum or a difference t of d and s, fc = fn = t, fv = d ^ s and
 * fh = d ^ s ^ t: V is the carry into bit 7 against the one out of it, for
 * both. I and T stay in m->sreg.
 * ------------------------------------------------------------------------ */

/* An enabled interrupt with its flag up: after SEI the program must stop
 * for it. Inside the interpreter the flags of every enabled interrupt are
 * current (the plan stops the interpreter at each one's moment). */
static bool irq_pending(const ab_mach_t *m)
{
    const uint8_t *d = m->data;
    if ((d[TIFR0] & d[TIMSK0]) | (d[TIFR1] & d[TIMSK1]) | (d[TIFR3] & d[TIMSK3]) | (d[TIFR4] & d[TIMSK4]))
        return true;
    if ((d[SPSR] & 0x80) && (d[SPCR] & 0x80)) return true;
    if ((d[ADCSRA] & 0x18) == 0x18) return true;
    if ((d[WDTCSR] & 0xC0) == 0xC0) return true;
    if (d[EECR] & 0x08) return true;
    return false;
}

typedef uint16_t u16a __attribute__((may_alias));

_Static_assert(offsetof(ab_mach_t, data) == AB_DOFF, "the registers are at M + AB_DOFF");

static uint16_t flash_word(const ab_mach_t *m, uint32_t pc)
{
    pc &= AB_FLASH_WORDS - 1;
    return m->flash[2 * pc] | (uint16_t)m->flash[2 * pc + 1] << 8;
}

/* C and Z, N, V, S and H of a sum or a difference r of d and s. */
static uint8_t sreg_sum(uint32_t d, uint32_t s, uint32_t t)
{
    uint32_t r = t & 255, h = d ^ s ^ t;
    uint32_t c = (t >> 8) & 1, n = r >> 7, v = ((h >> 7) ^ c) & 1;
    return (uint8_t)(c | (r == 0) << 1 | n << 2 | v << 3 | (n ^ v) << 4 | ((h >> 4) & 1) << 5);
}

/* One instruction, whole. True: the interpreter must stop after it (the
 * program touched what the peripherals' plan depends on, went to sleep, or
 * let in an interrupt that was waiting). */
/* In the table an instruction for step() is an F_SLOW entry. One of these four
 * has bit 15 set and, below, which it is and its two operands. */
static const uint8_t IO_OPS[4] = { OP_IN, OP_OUT, OP_SBIC, OP_SBIS };
static uint32_t s_slow_io;                          /* such an entry with zeros */

static bool step(ab_mach_t *m)
{
    uint8_t *const R = m->data;
    if (m->pc >= AB_FLASH_WORDS) {                  /* past the end: around */
        m->pc = 0;
        m->cycle++;
        return false;
    }
    const uint32_t pc = m->pc;
    /* the I/O instructions are most of what comes here: the table brings them
     * decoded (io_entry()) */
    const uint32_t w = m->dec[pc] - s_slow_io;
    const dop_t o = w < 0x2000 ? (dop_t){ IO_OPS[w >> 11], (w >> 6) & 31, w & 63 }
                               : decode(flash_word(m, pc), flash_word(m, pc + 1));
    const uint32_t a = o.a, b = o.b;
    uint32_t d, s, t;
    uint16_t adr;

#define ALL6   (SC | SZ | SN | SV | SS | SH)
#define FL(mask, v) (m->sreg = (uint8_t)((m->sreg & ~(mask)) | ((v) & (mask))))
#define LOGIC(r) FL(SZ | SN | SV | SS, ((r) == 0 ? SZ : 0) | ((r) & 0x80 ? SN | SS : 0))
/* an instruction that ends here: its words and its cycles */
#define END(w, c) do { m->pc = pc + (w); m->cycle += (c); } while (0)
#define SKIP_IF(cond) do { \
        if (cond) { \
            uint32_t n2 = pc + 1 < AB_FLASH_WORDS && two_words(decode(flash_word(m, pc + 1), 0).op) ? 2 : 1; \
            END(1 + n2, 1 + n2); \
        } else END(1, 1); \
        return false; \
    } while (0)
#define STOP() do { if (m->brk) { m->brk = false; return true; } return false; } while (0)
/* the store of an ST, an STS or a PUSH; SREG's own address sets it */
#define STORE(at, v) do { \
        uint16_t at_ = (uint16_t)(at); \
        if (at_ == SREG) { m->sreg = (v); return true; } \
        wr_data(m, at_, (v)); \
        if (at_ >= 0x100 && at_ < AB_RAM_END) return false; \
        STOP(); \
    } while (0)
#define W16(i)  (*(u16a *)(R + (i)))

    switch (o.op) {
    case OP_NOP: END(1, 1); return false;
    case OP_MOVW: W16(a) = W16(b); END(1, 1); return false;
    case OP_MUL: t = (uint32_t)R[a] * R[b]; goto mul;
    case OP_MULS: t = (uint16_t)((int8_t)R[a] * (int8_t)R[b]); goto mul;
    case OP_MULSU: t = (uint16_t)((int8_t)R[a] * R[b]); goto mul;
    case OP_FMUL: t = (uint32_t)R[a] * R[b]; goto fmul;
    case OP_FMULS: t = (uint16_t)((int8_t)R[a] * (int8_t)R[b]); goto fmul;
    case OP_FMULSU: t = (uint16_t)((int8_t)R[a] * R[b]); goto fmul;
    fmul:
        s = (t >> 15) & 1;
        t = (t << 1) & 0xFFFF;
        goto mul_flags;
    mul:
        s = (t >> 15) & 1;
    mul_flags:
        R[0] = (uint8_t)t;
        R[1] = (uint8_t)(t >> 8);
        FL(SC | SZ, s | (t == 0) << 1);
        END(1, 2);
        return false;
    case OP_ADD: d = R[a]; s = R[b]; t = d + s; goto add;
    case OP_ADC: d = R[a]; s = R[b]; t = d + s + (m->sreg & SC);
    add:
        R[a] = (uint8_t)t;
        FL(ALL6, sreg_sum(d, s, t));
        END(1, 1);
        return false;
    case OP_SUB: d = R[a]; s = R[b]; t = d - s; R[a] = (uint8_t)t; goto sub;
    case OP_SUBI: d = R[a]; s = b; t = d - s; R[a] = (uint8_t)t; goto sub;
    case OP_CP: d = R[a]; s = R[b]; t = d - s; goto sub;
    case OP_CPI: d = R[a]; s = b; t = d - s; goto sub;
    case OP_NEG: d = 0; s = R[a]; t = d - s; R[a] = (uint8_t)t;
    sub:
        FL(ALL6, sreg_sum(d, s, t));
        END(1, 1);
        return false;
    case OP_SBC: d = R[a]; s = R[b]; t = d - s - (m->sreg & SC); R[a] = (uint8_t)t; goto sbc;
    case OP_SBCI: d = R[a]; s = b; t = d - s - (m->sreg & SC); R[a] = (uint8_t)t; goto sbc;
    case OP_CPC: d = R[a]; s = R[b]; t = d - s - (m->sreg & SC);
    sbc:                                            /* Z only stays set */
        FL(ALL6, sreg_sum(d, s, t) & (uint8_t)(m->sreg | ~SZ));
        END(1, 1);
        return false;
    case OP_AND: t = R[a] & R[b]; goto logic;
    case OP_EOR: t = R[a] ^ R[b]; goto logic;
    case OP_OR: t = R[a] | R[b]; goto logic;
    case OP_ANDI: t = R[a] & b; goto logic;
    case OP_ORI: t = R[a] | b; goto logic;
    case OP_COM: t = (uint8_t)~R[a]; m->sreg |= SC;
    logic:
        R[a] = (uint8_t)t;
        LOGIC(t);
        END(1, 1);
        return false;
    case OP_MOV: R[a] = R[b]; END(1, 1); return false;
    case OP_LDI: R[a] = (uint8_t)b; END(1, 1); return false;
    case OP_SWAP: d = R[a]; R[a] = (uint8_t)(d << 4 | d >> 4); END(1, 1); return false;
    case OP_INC: t = (uint8_t)(R[a] + 1); s = t == 0x80; goto incdec;
    case OP_DEC: t = (uint8_t)(R[a] - 1); s = t == 0x7F;
    incdec:
        R[a] = (uint8_t)t;
        FL(SZ | SN | SV | SS, (t == 0) << 1 | (t >> 7) << 2 | s << 3 | ((t >> 7) ^ s) << 4);
        END(1, 1);
        return false;
    case OP_ASR: d = R[a]; t = d >> 1 | (d & 0x80); goto shift;
    case OP_LSR: d = R[a]; t = d >> 1; goto shift;
    case OP_ROR: d = R[a]; t = d >> 1 | (uint32_t)(m->sreg & SC) << 7;
    shift:
        s = d & 1;
        R[a] = (uint8_t)t;
        FL(SC | SZ | SN | SV | SS, s | (t == 0) << 1 | (t >> 7) << 2 | ((t >> 7) ^ s) << 3 | s << 4);
        END(1, 1);
        return false;
    case OP_ADIW:
        d = W16(a); t = (d + b) & 0xFFFF; s = (~t & d) >> 15 & 1;
        FL(SC | SZ | SN | SV | SS, s | (t == 0) << 1 | (t >> 15) << 2 | ((~d & t) >> 15 & 1) << 3 |
                                   ((t >> 15) ^ ((~d & t) >> 15 & 1)) << 4);
        W16(a) = (uint16_t)t;
        END(1, 2);
        return false;
    case OP_SBIW:
        d = W16(a); t = (d - b) & 0xFFFF; s = (t & ~d) >> 15 & 1;
        FL(SC | SZ | SN | SV | SS, s | (t == 0) << 1 | (t >> 15) << 2 | ((d & ~t) >> 15 & 1) << 3 |
                                   ((t >> 15) ^ ((d & ~t) >> 15 & 1)) << 4);
        W16(a) = (uint16_t)t;
        END(1, 2);
        return false;
    case OP_BSET: m->sreg |= (uint8_t)(1u << a); END(1, 1); return false;
    case OP_BCLR: m->sreg &= (uint8_t)~(1u << a); END(1, 1); return false;
    case OP_BLD:
        if (m->sreg & ST) R[a] |= (uint8_t)(1u << b); else R[a] &= (uint8_t)~(1u << b);
        END(1, 1);
        return false;
    case OP_BST: FL(ST, (R[a] >> b) & 1 ? ST : 0); END(1, 1); return false;

    case OP_CPSE: SKIP_IF(R[a] == R[b]);
    case OP_SBRC: SKIP_IF(!((R[a] >> b) & 1));
    case OP_SBRS: SKIP_IF((R[a] >> b) & 1);
    case OP_SBIC: case OP_SBIS: {
        uint8_t v = io_read(m, (uint16_t)(a + 0x20));
        SKIP_IF(((v >> b) & 1) == (o.op == OP_SBIS));
    }
    case OP_BRBS: case OP_BRBC:
        if (((m->sreg >> a) & 1) == (o.op == OP_BRBS)) {
            m->pc = (pc + 1 + (uint32_t)(int32_t)(int16_t)b) & (AB_FLASH_WORDS - 1);
            m->cycle += 2;
        } else {
            END(1, 1);
        }
        return false;

    case OP_RJMP:
        m->pc = (pc + 1 + (uint32_t)(int32_t)(int16_t)b) & (AB_FLASH_WORDS - 1);
        m->cycle += 2;
        return false;
    case OP_JMP: m->pc = b & (AB_FLASH_WORDS - 1); m->cycle += 3; return false;
    case OP_IJMP: m->pc = W16(30) & (AB_FLASH_WORDS - 1); m->cycle += 2; return false;
    /* a call pushes before its cycles are counted: a stack pointed at the
     * I/O registers sees the time it started at */
    case OP_RCALL:
        push_ret(m, pc + 1);
        m->pc = (pc + 1 + (uint32_t)(int32_t)(int16_t)b) & (AB_FLASH_WORDS - 1);
        m->cycle += 3;
        return false;
    case OP_ICALL:
        push_ret(m, pc + 1);
        m->pc = W16(30) & (AB_FLASH_WORDS - 1);
        m->cycle += 3;
        return false;
    case OP_CALL:
        push_ret(m, pc + 2);
        m->pc = b & (AB_FLASH_WORDS - 1);
        m->cycle += 4;
        return false;
    case OP_RET: case OP_RETI: {
        uint16_t sp = m->sp;
        uint32_t hi = rd(m, (uint16_t)(sp + 1)), lo = rd(m, (uint16_t)(sp + 2));
        m->sp = (uint16_t)(sp + 2);
        m->pc = (hi << 8 | lo) & (AB_FLASH_WORDS - 1);
        m->cycle += 4;
        if (o.op == OP_RET) return false;
        m->sreg |= SI;
        if (irq_pending(m)) { m->irq_hold = 1; return true; }
        return false;
    }

    case OP_LDDY: adr = (uint16_t)(W16(28) + b); goto load;
    case OP_LDDZ: adr = (uint16_t)(W16(30) + b); goto load;
    case OP_LDX: adr = W16(26); goto load;
    case OP_LDXP: adr = W16(26); W16(26) = (uint16_t)(adr + 1); goto load;
    case OP_LDMX: adr = (uint16_t)(W16(26) - 1); W16(26) = adr; goto load;
    case OP_LDYP: adr = W16(28); W16(28) = (uint16_t)(adr + 1); goto load;
    case OP_LDMY: adr = (uint16_t)(W16(28) - 1); W16(28) = adr; goto load;
    case OP_LDZP: adr = W16(30); W16(30) = (uint16_t)(adr + 1); goto load;
    case OP_LDMZ: adr = (uint16_t)(W16(30) - 1); W16(30) = adr; goto load;
    case OP_POP: adr = (uint16_t)(m->sp + 1); m->sp = adr;
    load:
        END(1, 2);
        R[a] = rd(m, adr);
        return false;
    case OP_LDS: END(2, 2); R[a] = rd(m, (uint16_t)b); return false;

    case OP_STDY: END(1, 2); STORE(W16(28) + b, R[a]);
    case OP_STDZ: END(1, 2); STORE(W16(30) + b, R[a]);
    case OP_STS: END(2, 2); STORE(b, R[a]);
    /* the value is read before the pointer moves: ST X+, r26 stores the old one */
    case OP_STX: s = R[a]; adr = W16(26); goto store;
    case OP_STXP: s = R[a]; adr = W16(26); W16(26) = (uint16_t)(adr + 1); goto store;
    case OP_STMX: s = R[a]; adr = (uint16_t)(W16(26) - 1); W16(26) = adr; goto store;
    case OP_STYP: s = R[a]; adr = W16(28); W16(28) = (uint16_t)(adr + 1); goto store;
    case OP_STMY: s = R[a]; adr = (uint16_t)(W16(28) - 1); W16(28) = adr; goto store;
    case OP_STZP: s = R[a]; adr = W16(30); W16(30) = (uint16_t)(adr + 1); goto store;
    case OP_STMZ: s = R[a]; adr = (uint16_t)(W16(30) - 1); W16(30) = adr; goto store;
    case OP_PUSH: s = R[a]; adr = m->sp; m->sp = (uint16_t)(adr - 1);
    store:
        END(1, 2);
        STORE(adr, (uint8_t)s);

    case OP_LPM0: R[0] = m->flash[W16(30) & (AB_FLASH_BYTES - 1)]; END(1, 3); return false;
    case OP_LPMZ: R[a] = m->flash[W16(30) & (AB_FLASH_BYTES - 1)]; END(1, 3); return false;
    case OP_LPMZP:
        adr = W16(30);
        R[a] = m->flash[adr & (AB_FLASH_BYTES - 1)];
        W16(30) = (uint16_t)(adr + 1);
        END(1, 3);
        return false;

    case OP_SEI:
        END(1, 1);
        if (!(m->sreg & SI)) {
            m->sreg |= SI;
            /* an interrupt waiting: it comes after the next instruction */
            if (irq_pending(m)) { m->irq_hold = 1; return true; }
        }
        return false;
    case OP_SLEEP:
        END(1, 1);
        if (R[SMCR] & 1) { m->sleeping = true; return true; }
        return false;
    case OP_WDR:
        END(1, 1);
        if (m->wdt_due) { wdt_arm(m); m->dirty = true; }
        return false;

    case OP_CBI: case OP_SBI: {
        uint16_t p = (uint16_t)(a + 0x20);
        uint8_t bit = (uint8_t)(1u << b);
        END(1, 2);
        if (p == PINB || p == PINC || p == PIND || p == PINE || p == PINF ||
            p == TIFR0 || p == TIFR1 || p == TIFR3 || p == TIFR4) {
            if (o.op == OP_SBI) io_write(m, p, bit);    /* a one toggles a port, or clears a flag */
        } else {
            uint8_t v = io_read(m, p);
            io_write(m, p, o.op == OP_SBI ? (uint8_t)(v | bit) : (uint8_t)(v & ~bit));
        }
        STOP();
    }
    case OP_IN:
        END(1, 1);
        if (b == 0x3F) R[a] = m->sreg;
        else if (b == 0x3D) R[a] = (uint8_t)m->sp;
        else if (b == 0x3E) R[a] = (uint8_t)(m->sp >> 8);
        else {
            /* waiting for the SPI (in SPSR; sbrs 7; rjmp back): the time the byte
             * still takes goes by at once, the loop sees it done the first time */
#ifndef AB_NO_SPI_FF
            if (b == SPSR - 0x20 && m->spi_busy && m->cycle < m->spi_done) m->cycle = m->spi_done;
#endif
            R[a] = io_read(m, (uint16_t)(b + 0x20));
        }
        return false;
    case OP_OUT:
        END(1, 1);
        if (b == 0x3F) {
            uint8_t was = m->sreg;
            m->sreg = R[a];
            if (!(was & SI) && (m->sreg & SI) && irq_pending(m)) { m->irq_hold = 1; return true; }
            return false;
        }
        if (b == 0x3D) { m->sp = (uint16_t)((m->sp & 0xFF00) | R[a]); return false; }
        if (b == 0x3E) { m->sp = (uint16_t)((m->sp & 0x00FF) | (uint16_t)R[a] << 8); return false; }
        io_write(m, (uint16_t)(b + 0x20), R[a]);
        STOP();
    default:
        END(1, 1);
        return false;
    }
#undef ALL6
#undef FL
#undef LOGIC
#undef END
#undef SKIP_IF
#undef STOP
#undef STORE
#undef W16
}

/* ---- the table exec() runs ------------------------------------------------ */

/* X marks what is done here; anything else is F_SLOW: step()'s. The last
 * block is the fused ones. */
#define FAST_OPS(X) \
    X(SLOW) X(NOP) X(MOVW) X(MOV) X(LDI) X(ADD) X(ADC) X(SUB) X(SBC) X(CP) X(CPC) X(CPI) X(SUBI) X(SBCI) \
    X(AND) X(OR) X(EOR) X(ANDI) X(ORI) X(COM) X(NEG) X(SWAP) X(INC) X(DEC) X(ASR) X(LSR) X(ROR) X(BST) X(BLD) \
    X(MUL) X(MULS) X(MULSU) X(ADIW) X(SBIW) \
    X(CPSE1) X(CPSE2) X(SBRC1) X(SBRC2) X(SBRS1) X(SBRS2) \
    X(LDDY) X(LDDZ) X(STDY) X(STDZ) X(LDSL) X(LDSH) X(STSL) X(STSH) \
    X(LDX) X(LDXP) X(LDMX) X(LDYP) X(LDMY) X(LDZP) X(LDMZ) X(STX) X(STXP) X(STMX) X(STYP) X(STMY) X(STZP) X(STMZ) \
    X(LPMZ) X(LPMZP) X(PUSH) X(POP) X(RET) X(CALL) X(RCALL) X(ICALL) X(IJMP) X(JMP) X(RJMP) \
    X(CLI) X(INSREG) X(BREQ) X(BRNE) X(BRCS) X(BRCC) X(BRMI) X(BRPL) X(BRLT) X(BRGE) X(BRTS) X(BRTC) \
    X(ADDW) X(SUBW) X(CPW) X(SUBIW) X(CPCPC) X(CPICPC) X(ADDADC) X(LDILDI) X(LDDYW) X(LDDZW) X(STDYW) X(LDSW) \
    X(PUSH2) X(POP2) X(LSRW) X(ASRW) X(DECNE) X(DECPL) X(SBIWNE) \
    X(SHR8) X(SAR8) X(SHL8) X(SHR16) X(SAR16) X(SHL16)

enum {
#define X(n) F_##n,
    FAST_OPS(X)
#undef X
    F_N
};

/* where each handler is from the first of them, and that one's address:
 * exec() fills it when called with no machine */
static uint16_t s_off[F_N];
static const void *s_base;

/* On the watch exec() may run from a copy in the internal RAM (ab_exec_code()):
 * it has a section of its own, with exec_end() behind it to say how long it
 * is. A copy works because nothing in it is relative to where it is but its
 * own jumps: no calls and no literals. tools/check_exec.sh sees to that. */
#ifdef __XTENSA__
#define EXEC_CODE __attribute__((noinline, no_reorder, section(".text.ab_exec")))
#else
#define EXEC_CODE __attribute__((noinline))
#endif
static int32_t exec(ab_mach_t *m, int32_t c);

/* Finds the handlers. False: the compiler laid them out further than an
 * entry can say (it does not: the function is a few KB). */
static bool find_handlers(void)
{
    exec(NULL, 0);
    s_slow_io = (uint32_t)s_off[F_SLOW] << 16 | 0x8000;
    return s_base != NULL;
}

#define DR(r)  ((uint32_t)(r) + AB_DOFF)        /* a register, from the machine */

static uint32_t ent(int f, uint32_t a, uint32_t b) { return (uint32_t)s_off[f] << 16 | (a & 255) << 8 | (b & 255); }
static uint32_t ent16(int f, uint32_t v) { return (uint32_t)s_off[f] << 16 | (v & 0xFFFF); }

static bool in_ram(uint32_t a) { return a >= 0x100 && a < AB_RAM_END; }

/* The loop at i that shifts a register, or a pair, as many times as a
 * counter says, or 0:
 *
 *     L:  lsr rh / asr rh / lsl rl       L:  lsr r / asr r / lsl r
 *         ror rl /        / rol rh           dec rc
 *         dec rc                             brne L, or brpl L
 *         brne L, or brpl L
 */
static uint32_t shift_loop(const dop_t *o)
{
    int kind;                                       /* 0 LSR, 1 ASR, 2 LSL */
    uint32_t r = o[0].a, n = 1;
    if (o[0].op == OP_LSR) kind = 0;
    else if (o[0].op == OP_ASR) kind = 1;
    else if (o[0].op == OP_ADD && o[0].a == o[0].b) kind = 2;
    else return 0;
    if (kind < 2 && o[1].op == OP_ROR && (r & 1) && o[1].a == r - 1) { r--; n = 2; }
    else if (kind == 2 && o[1].op == OP_ADC && o[1].a == o[1].b && !(r & 1) && o[1].a == r + 1) n = 2;
    const dop_t *q = o + n;
    if (q[0].op != OP_DEC || q[1].op != OP_BRBC || (int16_t)q[1].b != -(int)(n + 2)) return 0;
    uint32_t cnt = q[0].a;
    if (cnt == r || (n == 2 && cnt == r + 1)) return 0;
    if (q[1].a != 1 && q[1].a != 2) return 0;       /* Z, or N */
    static const uint8_t F[2][3] = { { F_SHR8, F_SAR8, F_SHL8 }, { F_SHR16, F_SAR16, F_SHL16 } };
    return ent(F[n - 1][kind], DR(r), DR(cnt) | (q[1].a == 2 ? 0x80 : 0));
}

/* The entry for the instruction o[0], with the three after it at hand. */
static uint32_t entry(const dop_t *o, uint32_t next_two)
{
    const uint32_t a = o->a, b = o->b;
    const dop_t *q = o + 1;
    uint32_t w = shift_loop(o);
    if (w) return w;
    bool pair = !(a & 1) && !(b & 1) && q->a == a + 1 && q->b == b + 1;     /* ADD r24,r22; ADC r25,r23 */
    switch (o->op) {
    case OP_NOP: return ent(F_NOP, 0, 0);
    case OP_MOVW: return ent(F_MOVW, DR(a), DR(b));
    case OP_MOV: return ent(F_MOV, DR(a), DR(b));
    case OP_LDI: return ent(q->op == OP_LDI ? F_LDILDI : F_LDI, DR(a), b);
    case OP_ADD:
        if (q->op == OP_ADC) return ent(pair ? F_ADDW : F_ADDADC, DR(a), DR(b));
        return ent(F_ADD, DR(a), DR(b));
    case OP_ADC: return ent(F_ADC, DR(a), DR(b));
    case OP_SUB: return ent(q->op == OP_SBC && pair ? F_SUBW : F_SUB, DR(a), DR(b));
    case OP_SBC: return ent(F_SBC, DR(a), DR(b));
    case OP_CP:
        if (q->op == OP_CPC) return ent(pair ? F_CPW : F_CPCPC, DR(a), DR(b));
        return ent(F_CP, DR(a), DR(b));
    case OP_CPC: return ent(F_CPC, DR(a), DR(b));
    case OP_CPI: return ent(q->op == OP_CPC ? F_CPICPC : F_CPI, DR(a), b);
    case OP_SUBI: return ent(q->op == OP_SBCI && !(a & 1) && q->a == a + 1 ? F_SUBIW : F_SUBI, DR(a), b);
    case OP_SBCI: return ent(F_SBCI, DR(a), b);
    case OP_AND: return ent(F_AND, DR(a), DR(b));
    case OP_OR: return ent(F_OR, DR(a), DR(b));
    case OP_EOR: return ent(F_EOR, DR(a), DR(b));
    case OP_ANDI: return ent(F_ANDI, DR(a), b);
    case OP_ORI: return ent(F_ORI, DR(a), b);
    case OP_COM: return ent(F_COM, DR(a), 0);
    case OP_NEG: return ent(F_NEG, DR(a), 0);
    case OP_SWAP: return ent(F_SWAP, DR(a), 0);
    case OP_INC: return ent(F_INC, DR(a), 0);
    case OP_DEC:
        if (q->op == OP_BRBC && q->a == 1) return ent(F_DECNE, DR(a), 0);
        if (q->op == OP_BRBC && q->a == 2) return ent(F_DECPL, DR(a), 0);
        return ent(F_DEC, DR(a), 0);
    case OP_ASR: return ent((a & 1) && q->op == OP_ROR && q->a == a - 1 ? F_ASRW : F_ASR, DR(a), 0);
    case OP_LSR: return ent((a & 1) && q->op == OP_ROR && q->a == a - 1 ? F_LSRW : F_LSR, DR(a), 0);
    case OP_ROR: return ent(F_ROR, DR(a), 0);
    case OP_BST: return ent(F_BST, DR(a), b);
    case OP_BLD: return ent(F_BLD, DR(a), b);
    case OP_MUL: return ent(F_MUL, DR(a), DR(b));
    case OP_MULS: return ent(F_MULS, DR(a), DR(b));
    case OP_MULSU: return ent(F_MULSU, DR(a), DR(b));
    case OP_ADIW: return ent(F_ADIW, DR(a), b);
    case OP_SBIW: return ent(q->op == OP_BRBC && q->a == 1 ? F_SBIWNE : F_SBIW, DR(a), b);
    case OP_CPSE: return ent(next_two ? F_CPSE2 : F_CPSE1, DR(a), DR(b));
    case OP_SBRC: return ent(next_two ? F_SBRC2 : F_SBRC1, DR(a), b);
    case OP_SBRS: return ent(next_two ? F_SBRS2 : F_SBRS1, DR(a), b);
    case OP_LDDY: return ent(q->op == OP_LDDY && q->a == a + 1 && q->b == b + 1 && a != 27 && a != 28 ? F_LDDYW : F_LDDY, DR(a), b);
    case OP_LDDZ: return ent(q->op == OP_LDDZ && q->a == a + 1 && q->b == b + 1 && a < 28 ? F_LDDZW : F_LDDZ, DR(a), b);
    case OP_STDY: return ent(q->op == OP_STDY && q->a + 1u == a && q->b + 1u == b ? F_STDYW : F_STDY, DR(a), b);
    case OP_STDZ: return ent(F_STDZ, DR(a), b);
    case OP_LDS:
        /* the address is in the RAM: known here, never asked again */
        if (!in_ram(b)) break;
        if (o[2].op == OP_LDS && o[2].a == a + 1 && o[2].b == b + 1 && in_ram(b + 1) && !(a & 1))
            return ent16(F_LDSW, (a >> 1) << 12 | b);
        return ent16(a < 16 ? F_LDSL : F_LDSH, (a & 15) << 12 | b);
    case OP_STS:
        if (!in_ram(b)) break;
        return ent16(a < 16 ? F_STSL : F_STSH, (a & 15) << 12 | b);
    case OP_LDX: return ent(F_LDX, DR(a), 0);
    case OP_LDXP: return ent(F_LDXP, DR(a), 0);
    case OP_LDMX: return ent(F_LDMX, DR(a), 0);
    case OP_LDYP: return ent(F_LDYP, DR(a), 0);
    case OP_LDMY: return ent(F_LDMY, DR(a), 0);
    case OP_LDZP: return ent(F_LDZP, DR(a), 0);
    case OP_LDMZ: return ent(F_LDMZ, DR(a), 0);
    case OP_STX: return ent(F_STX, DR(a), 0);
    case OP_STXP: return ent(F_STXP, DR(a), 0);
    case OP_STMX: return ent(F_STMX, DR(a), 0);
    case OP_STYP: return ent(F_STYP, DR(a), 0);
    case OP_STMY: return ent(F_STMY, DR(a), 0);
    case OP_STZP: return ent(F_STZP, DR(a), 0);
    case OP_STMZ: return ent(F_STMZ, DR(a), 0);
    case OP_LPM0: return ent(F_LPMZ, DR(0), 0);
    case OP_LPMZ: return ent(F_LPMZ, DR(a), 0);
    case OP_LPMZP: return ent(F_LPMZP, DR(a), 0);
    case OP_PUSH: return ent(q->op == OP_PUSH ? F_PUSH2 : F_PUSH, DR(a), 0);
    case OP_POP: return ent(q->op == OP_POP ? F_POP2 : F_POP, DR(a), 0);
    case OP_RET: return ent(F_RET, 0, 0);
    case OP_ICALL: return ent(F_ICALL, 0, 0);
    case OP_IJMP: return ent(F_IJMP, 0, 0);
    case OP_BCLR:
        if (a == 7) return ent(F_CLI, 0, 0);
        break;
    case OP_IN:
        if (b == SREG - 0x20) return ent(F_INSREG, DR(a), 0);
        /* fall through */
    case OP_OUT: case OP_SBIC: case OP_SBIS:
        for (uint32_t k = 0; k < 4; k++)
            if (IO_OPS[k] == o->op) return s_slow_io | k << 11 | a << 6 | b;
        break;
    default: break;
    }
    return ent(F_SLOW, 0, 0);
}

static void decode_all(ab_mach_t *m)
{
    if (!s_base) find_handlers();
    dop_t o[6];
    memset(o, 0, sizeof o);
    for (uint32_t k = 0; k < 5; k++) o[k] = decode(flash_word(m, k), flash_word(m, k + 1));
    for (uint32_t i = 0; i < AB_FLASH_WORDS; i++) {
        uint32_t w;
        const uint32_t last = AB_FLASH_WORDS - 1;
        switch (o[0].op) {
        /* a jump carries how far it goes, in entries */
        case OP_RJMP: case OP_RCALL: case OP_BRBS: case OP_BRBC: {
            static const uint8_t SET[8] = { F_BRCS, F_BREQ, F_BRMI, F_SLOW, F_BRLT, F_SLOW, F_BRTS, F_SLOW };
            static const uint8_t CLR[8] = { F_BRCC, F_BRNE, F_BRPL, F_SLOW, F_BRGE, F_SLOW, F_BRTC, F_SLOW };
            uint32_t to = (i + 1 + (uint32_t)(int32_t)(int16_t)o[0].b) & last;
            int f = o[0].op == OP_RJMP ? F_RJMP : o[0].op == OP_RCALL ? F_RCALL
                  : o[0].op == OP_BRBS ? SET[o[0].a & 7] : CLR[o[0].a & 7];
            w = ent16(f, to - i);
            break;
        }
        case OP_JMP: w = ent16(F_JMP, (o[0].b & last) - i); break;
        case OP_CALL: w = ent16(F_CALL, (o[0].b & last) - i); break;
        default:
            /* nothing fused over the end of the flash */
            if (i + 5 > last) {
                dop_t one[4] = { o[0] };
                w = entry(one, i < last && two_words(o[1].op));
            } else {
                w = entry(o, two_words(o[1].op));
            }
            break;
        }
        m->dec[i] = w;
        memmove(o, o + 1, 4 * sizeof o[0]);
        o[4] = decode(flash_word(m, i + 5), flash_word(m, i + 6));
    }
    m->dec[AB_FLASH_WORDS] = m->dec[AB_FLASH_WORDS + 1] = ent(F_SLOW, 0, 0);
}

/* ---------------------------------------------------------------------------
 * exec(): from m->pc, for c cycles. Returns the cycles left: none or less,
 * or what remains when the instruction at m->pc is step()'s. SREG's lazy
 * values are in the machine on the way in and out.
 * ------------------------------------------------------------------------ */
#define likely(x)   __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

static EXEC_CODE int32_t exec(ab_mach_t *m, int32_t c)
{
    if (unlikely(!m)) {
        static const void *const T[F_N] = {
#define X(n) [F_##n] = &&L_##n,
            FAST_OPS(X)
#undef X
        };
        uintptr_t lo = UINTPTR_MAX, hi = 0;
        for (int i = 0; i < F_N; i++) {
            uintptr_t p = (uintptr_t)T[i];
            if (p < lo) lo = p;
            if (p > hi) hi = p;
        }
        if (hi - lo > 0xFFFF) return 0;
        for (int i = 0; i < F_N; i++) s_off[i] = (uint16_t)((uintptr_t)T[i] - lo);
        s_base = (const void *)lo;
        return 0;
    }

    uint8_t *const M = (uint8_t *)m;
    const uint8_t *const base = m->code;
    const uint32_t *p = m->dec + m->pc;
    uint32_t w;
    uint32_t fc = m->fc, fz = m->fz, fn = m->fn, fv = m->fv, fh = m->fh;

/* a register by its offset from the machine; its operands' two fields */
#define RA       M[(w >> 8) & 255]
#define RB       M[w & 255]
#define KB       (w & 255)
#define PAIR(o)  (*(u16a *)(M + (o)))
#define WA       PAIR((w >> 8) & 255)
#define WB       PAIR(w & 255)
#define X_       PAIR(AB_DOFF + 26)
#define Y_       PAIR(AB_DOFF + 28)
#define Z_       PAIR(AB_DOFF + 30)
#define CARRY    ((fc >> 8) & 1)
/* the RAM is pages 1 to 10 of the data space */
#define RAM(a)   likely((((a) - 0x100u) >> 8) < 10u)
#define AT(a)    (M + (a))[AB_DOFF]
#define DISP     ((int32_t)(int16_t)w)
#define GO()     do { w = *p; goto *(const void *)(base + (w >> 16)); } while (0)
#define NEXT(n, cyc) do { p += (n); c -= (cyc); if (unlikely(c <= 0)) goto out; GO(); } while (0)
#define JUMP(cyc)    do { p += DISP; c -= (cyc); if (unlikely(c <= 0)) goto out; GO(); } while (0)
/* the second instruction of a pair runs only if there are cycles left
 * after the first: otherwise step() does the first alone */
#define NEEDS(cyc)   do { if (unlikely(c <= (cyc))) goto L_SLOW; } while (0)
#define SUM(d, s, t) do { fv = (d) ^ (s); fc = fn = (t); fh = fv ^ (t); fz = (t) & 255; } while (0)
#define SUMZ(d, s, t) do { fv = (d) ^ (s); fc = fn = (t); fh = fv ^ (t); fz |= (t) & 255; } while (0)
#define LOGIC(r)     do { fz = fn = fv = (r); } while (0)

    if (c <= 0) goto out;
    GO();

L_NOP:  NEXT(1, 1);
L_MOVW: WA = WB; NEXT(1, 1);
L_MOV:  RA = RB; NEXT(1, 1);
L_LDI:  RA = (uint8_t)w; NEXT(1, 1);
L_ADD:  { uint8_t *a = &RA; uint32_t d = *a, s = RB, t = d + s; *a = (uint8_t)t; SUM(d, s, t); NEXT(1, 1); }
L_ADC:  { uint8_t *a = &RA; uint32_t d = *a, s = RB, t = d + s + CARRY; *a = (uint8_t)t; SUM(d, s, t); NEXT(1, 1); }
L_SUB:  { uint8_t *a = &RA; uint32_t d = *a, s = RB, t = d - s; *a = (uint8_t)t; SUM(d, s, t); NEXT(1, 1); }
L_SBC:  { uint8_t *a = &RA; uint32_t d = *a, s = RB, t = d - s - CARRY; *a = (uint8_t)t; SUMZ(d, s, t); NEXT(1, 1); }
L_CP:   { uint32_t d = RA, s = RB, t = d - s; SUM(d, s, t); NEXT(1, 1); }
L_CPC:  { uint32_t d = RA, s = RB, t = d - s - CARRY; SUMZ(d, s, t); NEXT(1, 1); }
L_CPI:  { uint32_t d = RA, s = KB, t = d - s; SUM(d, s, t); NEXT(1, 1); }
L_SUBI: { uint8_t *a = &RA; uint32_t d = *a, s = KB, t = d - s; *a = (uint8_t)t; SUM(d, s, t); NEXT(1, 1); }
L_SBCI: { uint8_t *a = &RA; uint32_t d = *a, s = KB, t = d - s - CARRY; *a = (uint8_t)t; SUMZ(d, s, t); NEXT(1, 1); }
L_AND:  { uint8_t *a = &RA; uint32_t r = *a & RB; *a = (uint8_t)r; LOGIC(r); NEXT(1, 1); }
L_OR:   { uint8_t *a = &RA; uint32_t r = *a | RB; *a = (uint8_t)r; LOGIC(r); NEXT(1, 1); }
L_EOR:  { uint8_t *a = &RA; uint32_t r = *a ^ RB; *a = (uint8_t)r; LOGIC(r); NEXT(1, 1); }
L_ANDI: { uint8_t *a = &RA; uint32_t r = *a & w; *a = (uint8_t)r; LOGIC(r); NEXT(1, 1); }
L_ORI:  { uint8_t *a = &RA; uint32_t r = *a | KB; *a = (uint8_t)r; LOGIC(r); NEXT(1, 1); }
L_COM:  { uint8_t *a = &RA; uint32_t r = *a ^ 255u; *a = (uint8_t)r; LOGIC(r); fc = 0x100; NEXT(1, 1); }
L_NEG:  { uint8_t *a = &RA; uint32_t s = *a, t = 0u - s; *a = (uint8_t)t; SUM(0u, s, t); NEXT(1, 1); }
L_SWAP: { uint8_t *a = &RA; uint32_t d = *a; *a = (uint8_t)(d << 4 | d >> 4); NEXT(1, 1); }
/* S of INC and DEC falls out of the sum with 1, whose bit 7 is not set */
L_INC:  { uint8_t *a = &RA; fv = *a; fn = fv + 1; *a = (uint8_t)fn; fz = fn & 255; NEXT(1, 1); }
L_DEC:  { uint8_t *a = &RA; fv = *a; fn = fv - 1; *a = (uint8_t)fn; fz = fn & 255; NEXT(1, 1); }
/* a right shift: C is the bit that fell, and S is C */
L_ASR:  { uint8_t *a = &RA; uint32_t d = *a; fz = fn = d >> 1 | (d & 0x80); *a = (uint8_t)fn; fc = d << 8; fv = d << 7; NEXT(1, 1); }
L_LSR:  { uint8_t *a = &RA; uint32_t d = *a; fz = fn = d >> 1; *a = (uint8_t)fn; fc = d << 8; fv = d << 7; NEXT(1, 1); }
L_ROR:  { uint8_t *a = &RA; uint32_t d = *a; fz = fn = (d | (fc & 0x100)) >> 1; *a = (uint8_t)fn; fc = d << 8; fv = d << 7; NEXT(1, 1); }
L_BST:  { uint32_t v = RA >> (w & 7); m->sreg = (uint8_t)((m->sreg & ~ST) | (v & 1) << 6); NEXT(1, 1); }
L_BLD:  { uint8_t *a = &RA; uint32_t k = w & 7; *a = (uint8_t)((*a & ~(1u << k)) | ((m->sreg >> 6) & 1u) << k); NEXT(1, 1); }
L_MUL:  { uint32_t r = (uint32_t)RA * RB; PAIR(AB_DOFF) = (uint16_t)r; fz = r; fc = r >> 7; NEXT(1, 2); }
L_MULS: { uint32_t r = (uint32_t)((int8_t)RA * (int8_t)RB) & 0xFFFF; PAIR(AB_DOFF) = (uint16_t)r; fz = r; fc = r >> 7; NEXT(1, 2); }
L_MULSU: { uint32_t r = (uint32_t)((int8_t)RA * (int)RB) & 0xFFFF; PAIR(AB_DOFF) = (uint16_t)r; fz = r; fc = r >> 7; NEXT(1, 2); }
/* the high byte's sum with the carry in: the same flags as an 8-bit one */
L_ADIW: { u16a *a = &WA; uint32_t d = *a, t = d + KB; *a = (uint16_t)t; fv = d >> 8; fc = fn = t >> 8; fz = t & 0xFFFF; NEXT(1, 2); }
L_SBIW: { u16a *a = &WA; uint32_t d = *a, t = d - KB; *a = (uint16_t)t; fv = d >> 8; fc = fn = t >> 8; fz = t & 0xFFFF; NEXT(1, 2); }

/* skips, of an instruction of one word or of two */
L_CPSE1: if (RA == RB) NEXT(2, 2); NEXT(1, 1);
L_CPSE2: if (RA == RB) NEXT(3, 3); NEXT(1, 1);
L_SBRC1: if (!((RA >> (w & 7)) & 1)) NEXT(2, 2); NEXT(1, 1);
L_SBRC2: if (!((RA >> (w & 7)) & 1)) NEXT(3, 3); NEXT(1, 1);
L_SBRS1: if ((RA >> (w & 7)) & 1) NEXT(2, 2); NEXT(1, 1);
L_SBRS2: if ((RA >> (w & 7)) & 1) NEXT(3, 3); NEXT(1, 1);

/* loads and stores: the RAM here, a register or an I/O register in step() */
L_LDDY: { uint32_t a = Y_ + KB; if (RAM(a)) { RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDDZ: { uint32_t a = Z_ + KB; if (RAM(a)) { RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_STDY: { uint32_t a = Y_ + KB; if (RAM(a)) { AT(a) = RA; NEXT(1, 2); } goto L_SLOW; }
L_STDZ: { uint32_t a = Z_ + KB; if (RAM(a)) { AT(a) = RA; NEXT(1, 2); } goto L_SLOW; }
L_LDSL: (M + ((w >> 12) & 15))[AB_DOFF] = AT(w & 0xFFF); NEXT(2, 2);
L_LDSH: (M + ((w >> 12) & 15))[AB_DOFF + 16] = AT(w & 0xFFF); NEXT(2, 2);
L_STSL: AT(w & 0xFFF) = (M + ((w >> 12) & 15))[AB_DOFF]; NEXT(2, 2);
L_STSH: AT(w & 0xFFF) = (M + ((w >> 12) & 15))[AB_DOFF + 16]; NEXT(2, 2);
/* the pointer is written first: LD r26, X+ keeps what it loaded */
L_LDX:  { uint32_t a = X_; if (RAM(a)) { RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDXP: { uint32_t a = X_; if (RAM(a)) { X_ = (uint16_t)(a + 1); RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDMX: { uint32_t a = X_ - 1u; if (RAM(a)) { X_ = (uint16_t)a; RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDYP: { uint32_t a = Y_; if (RAM(a)) { Y_ = (uint16_t)(a + 1); RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDMY: { uint32_t a = Y_ - 1u; if (RAM(a)) { Y_ = (uint16_t)a; RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDZP: { uint32_t a = Z_; if (RAM(a)) { Z_ = (uint16_t)(a + 1); RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
L_LDMZ: { uint32_t a = Z_ - 1u; if (RAM(a)) { Z_ = (uint16_t)a; RA = AT(a); NEXT(1, 2); } goto L_SLOW; }
/* the value is read first: ST X+, r26 stores the old one */
L_STX:  { uint32_t a = X_; if (RAM(a)) { AT(a) = RA; NEXT(1, 2); } goto L_SLOW; }
L_STXP: { uint32_t a = X_; if (RAM(a)) { AT(a) = RA; X_ = (uint16_t)(a + 1); NEXT(1, 2); } goto L_SLOW; }
L_STMX: { uint32_t a = X_ - 1u; if (RAM(a)) { AT(a) = RA; X_ = (uint16_t)a; NEXT(1, 2); } goto L_SLOW; }
L_STYP: { uint32_t a = Y_; if (RAM(a)) { AT(a) = RA; Y_ = (uint16_t)(a + 1); NEXT(1, 2); } goto L_SLOW; }
L_STMY: { uint32_t a = Y_ - 1u; if (RAM(a)) { AT(a) = RA; Y_ = (uint16_t)a; NEXT(1, 2); } goto L_SLOW; }
L_STZP: { uint32_t a = Z_; if (RAM(a)) { AT(a) = RA; Z_ = (uint16_t)(a + 1); NEXT(1, 2); } goto L_SLOW; }
L_STMZ: { uint32_t a = Z_ - 1u; if (RAM(a)) { AT(a) = RA; Z_ = (uint16_t)a; NEXT(1, 2); } goto L_SLOW; }
L_LPMZ: RA = m->flash[Z_ & (AB_FLASH_BYTES - 1)]; NEXT(1, 3);
L_LPMZP: { uint32_t z = Z_; RA = m->flash[z & (AB_FLASH_BYTES - 1)]; Z_ = (uint16_t)(z + 1); NEXT(1, 3); }
L_PUSH: { uint32_t sp = m->sp; if (RAM(sp)) { AT(sp) = RA; m->sp = (uint16_t)(sp - 1); NEXT(1, 2); } goto L_SLOW; }
L_POP:  { uint32_t sp = m->sp + 1u; if (RAM(sp)) { m->sp = (uint16_t)sp; RA = AT(sp); NEXT(1, 2); } goto L_SLOW; }

L_RET: {
    uint32_t sp = m->sp + 1u;
    if (RAM(sp) && RAM(sp + 1)) {
        uint32_t t = (uint32_t)AT(sp) << 8 | AT(sp + 1);
        m->sp = (uint16_t)(sp + 1);
        p = m->dec + (t & (AB_FLASH_WORDS - 1));
        NEXT(0, 4);
    }
    goto L_SLOW;
}
#define CALL_TO(len, cyc, where) do { \
        uint32_t sp = m->sp, sq = sp - 1u; \
        if (RAM(sp) && RAM(sq)) { \
            uint32_t ret = (uint32_t)(p - m->dec) + (len); \
            AT(sp) = (uint8_t)ret; AT(sq) = (uint8_t)(ret >> 8); \
            m->sp = (uint16_t)(sq - 1); \
            where; \
            NEXT(0, cyc); \
        } \
        goto L_SLOW; \
    } while (0)
L_CALL:  CALL_TO(2, 4, p += DISP);
L_RCALL: CALL_TO(1, 3, p += DISP);
L_ICALL: CALL_TO(1, 3, p = m->dec + (Z_ & (AB_FLASH_WORDS - 1)));
L_IJMP:  p = m->dec + (Z_ & (AB_FLASH_WORDS - 1)); NEXT(0, 2);
L_JMP:   JUMP(3);
L_RJMP:  JUMP(2);
L_CLI:   m->sreg &= (uint8_t)~SI; NEXT(1, 1);
/* as sreg_whole(): */
L_INSREG: {
    uint32_t n = (fn >> 7) & 1, v = ((fv >> 7) ^ (fn >> 8)) & 1, r = m->sreg & (SI | ST);
    r |= CARRY | n << 2 | (n ^ v) << 3 | v << 4 | ((fh >> 4) & 1) << 5;
    if (!fz) r |= SZ;
    RA = (uint8_t)r;
    NEXT(1, 1);
}
L_BREQ:  if (!fz) JUMP(2); NEXT(1, 1);
L_BRNE:  if (fz) JUMP(2); NEXT(1, 1);
L_BRCS:  if (fc & 0x100) JUMP(2); NEXT(1, 1);
L_BRCC:  if (!(fc & 0x100)) JUMP(2); NEXT(1, 1);
L_BRMI:  if (fn & 0x80) JUMP(2); NEXT(1, 1);
L_BRPL:  if (!(fn & 0x80)) JUMP(2); NEXT(1, 1);
L_BRLT:  if (((fn >> 1) ^ fv) & 0x80) JUMP(2); NEXT(1, 1);
L_BRGE:  if (!(((fn >> 1) ^ fv) & 0x80)) JUMP(2); NEXT(1, 1);
L_BRTS:  if (m->sreg & ST) JUMP(2); NEXT(1, 1);
L_BRTC:  if (!(m->sreg & ST)) JUMP(2); NEXT(1, 1);

/* ---- two at once ---- */

/* a register pair with a register pair: the flags are the high byte's */
L_ADDW:  { NEEDS(1); u16a *a = &WA; uint32_t d = *a, s = WB, t = d + s; *a = (uint16_t)t; d ^= s; t >>= 8; fv = d >> 8; fc = fn = t; fh = fv ^ t; fz = t & 255; NEXT(2, 2); }
L_SUBW:  { NEEDS(1); u16a *a = &WA; uint32_t d = *a, s = WB, t = d - s; *a = (uint16_t)t; d ^= s; fz = t & 0xFFFF; t >>= 8; fv = d >> 8; fc = fn = t; fh = fv ^ t; NEXT(2, 2); }
L_CPW:   { NEEDS(1); uint32_t d = WA, s = WB, t = d - s; d ^= s; fz = t & 0xFFFF; t >>= 8; fv = d >> 8; fc = fn = t; fh = fv ^ t; NEXT(2, 2); }
L_SUBIW: { NEEDS(1); u16a *a = &WA; uint32_t d = *a, s = KB | (p[1] & 255) << 8, t = d - s; *a = (uint16_t)t; d ^= s; fz = t & 0xFFFF; t >>= 8; fv = d >> 8; fc = fn = t; fh = fv ^ t; NEXT(2, 2); }
/* any registers: only the carry, and Z, go from the first to the second */
L_ADDADC: { NEEDS(1); uint8_t *a = &RA; uint32_t t = (uint32_t)*a + RB; *a = (uint8_t)t; w = p[1]; a = &RA; uint32_t d = *a, s = RB; t = d + s + ((t >> 8) & 1); *a = (uint8_t)t; SUM(d, s, t); NEXT(2, 2); }
L_CPCPC: { NEEDS(1); fz = (uint32_t)RA - RB; w = p[1]; uint32_t d = RA, s = RB, t = d - s - (fz >> 31); fz &= 255; SUMZ(d, s, t); NEXT(2, 2); }
L_CPICPC: { NEEDS(1); fz = (uint32_t)RA - KB; w = p[1]; uint32_t d = RA, s = RB, t = d - s - (fz >> 31); fz &= 255; SUMZ(d, s, t); NEXT(2, 2); }
L_LDILDI: { NEEDS(1); RA = (uint8_t)w; w = p[1]; RA = (uint8_t)w; NEXT(2, 2); }
/* Half in the RAM and half out is step()'s, not the single one's: there the
 * compiler knows the address and takes it from a literal (EXEC_CODE). */
/* LDD r24, Y+1; LDD r25, Y+2. Not when it loads the pointer itself (entry()) */
L_LDDYW: { NEEDS(2); uint32_t a = Y_ + KB; if (RAM(a) && RAM(a + 1)) { uint8_t *r = &RA; r[0] = AT(a); r[1] = AT(a + 1); NEXT(2, 4); } goto L_SLOW; }
L_LDDZW: { NEEDS(2); uint32_t a = Z_ + KB; if (RAM(a) && RAM(a + 1)) { uint8_t *r = &RA; r[0] = AT(a); r[1] = AT(a + 1); NEXT(2, 4); } goto L_SLOW; }
/* STD Y+2, r25; STD Y+1, r24: the high byte first, as avr-gcc writes them */
L_STDYW: { NEEDS(2); uint32_t a = Y_ + KB; if (RAM(a) && RAM(a - 1)) { uint8_t *r = &RA; AT(a) = r[0]; AT(a - 1) = r[-1]; NEXT(2, 4); } goto L_SLOW; }
L_LDSW:  { NEEDS(2); uint8_t *a = M + (w & 0xFFF) + AB_DOFF; uint8_t *r = M + ((w >> 11) & 30) + AB_DOFF; r[0] = a[0]; r[1] = a[1]; NEXT(4, 4); }
L_PUSH2: { NEEDS(2); uint32_t sp = m->sp, sq = sp - 1u; if (RAM(sp) && RAM(sq)) { AT(sp) = RA; w = p[1]; AT(sq) = RA; m->sp = (uint16_t)(sq - 1); NEXT(2, 4); } goto L_SLOW; }
L_POP2:  { NEEDS(2); uint32_t sp = m->sp + 1u; if (RAM(sp) && RAM(sp + 1)) { RA = AT(sp); w = p[1]; RA = AT(sp + 1); m->sp = (uint16_t)(sp + 1); NEXT(2, 4); } goto L_SLOW; }
/* LSR r25; ROR r24 (RA is the high one) */
L_LSRW:  { NEEDS(1); u16a *a = &PAIR(((w >> 8) & 255) - 1); uint32_t d = *a, t = d >> 1; *a = (uint16_t)t; fc = d << 8; fv = d << 7; fz = fn = t & 255; NEXT(2, 2); }
L_ASRW:  { NEEDS(1); u16a *a = &PAIR(((w >> 8) & 255) - 1); uint32_t d = *a, t = (uint32_t)((int32_t)(int16_t)d >> 1); *a = (uint16_t)t; fc = d << 8; fv = d << 7; fz = fn = t & 255; NEXT(2, 2); }
L_DECNE: { NEEDS(1); uint8_t *a = &RA; fv = *a; fn = fv - 1; *a = (uint8_t)fn; fz = fn & 255; w = *++p; if (fz) JUMP(3); NEXT(1, 2); }
L_DECPL: { NEEDS(1); uint8_t *a = &RA; fv = *a; fn = fv - 1; *a = (uint8_t)fn; fz = fn & 255; w = *++p; if (!(fn & 0x80)) JUMP(3); NEXT(1, 2); }
L_SBIWNE: { NEEDS(2); u16a *a = &WA; uint32_t d = *a, t = d - KB; *a = (uint16_t)t; fv = d >> 8; fc = fn = t >> 8; fz = t & 0xFFFF; w = *++p; if (fz) JUMP(4); NEXT(1, 3); }

/* ---- a whole loop of shifts ----
 *
 * The counter v and the branch give the passes: v + 1 for BRPL, v for BRNE.
 * A pass is n shifts, the DEC and the branch: n + 3 cycles, one less in the
 * last. A count out of the ordinary, or a loop the budget would cut, goes
 * an instruction at a time. After the loop N, Z, V and S are the DEC's
 * (it ends at 0, or at -1), C is the last bit out. */
#define SHIFT_LOOP(n, body) do { \
        uint8_t *ct = M + (w & 127); \
        uint32_t pl = (w >> 7) & 1, k = *ct + pl - 1; \
        int32_t left = c - (int32_t)(k * ((n) + 3) + (n) + 2); \
        if (unlikely(k > 30) || unlikely(left <= 0)) goto L_SLOW; \
        body; \
        c = left; \
        fn = 0u - pl; fv = 0; fz = fn & 255; \
        *ct = (uint8_t)fn; \
        p += (n) + 2; \
        GO(); \
    } while (0)
#define RIGHT(ty, x) do { ty *a = (ty *)&RA; uint32_t y = (uint32_t)((int32_t)(x) >> k); fc = y << 8; *a = (ty)(y >> 1); } while (0)
L_SHR8:  SHIFT_LOOP(1, RIGHT(uint8_t, *a));
L_SAR8:  SHIFT_LOOP(1, RIGHT(uint8_t, (int8_t)*a));
L_SHR16: SHIFT_LOOP(2, RIGHT(u16a, *a));
L_SAR16: SHIFT_LOOP(2, RIGHT(u16a, (int16_t)*a));
/* the left ones are sums (ADD r, r; ADC r, r), so they set H too */
L_SHL8:  SHIFT_LOOP(1, uint8_t *a = &RA; uint32_t t = ((uint32_t)*a << k) << 1; *a = (uint8_t)t; fc = fh = t);
L_SHL16: SHIFT_LOOP(2, u16a *a = &WA; uint32_t t = ((uint32_t)*a << k) << 1; *a = (uint16_t)t; fc = fh = t >> 8);

L_SLOW:
out:
    m->pc = (uint32_t)(p - m->dec);
    m->fc = fc; m->fz = fz; m->fn = fn; m->fv = fv; m->fh = fh;
    return c;
}
#undef W16
#undef STORE

#ifdef __XTENSA__
static EXEC_CODE __attribute__((used)) void exec_end(void) { __asm__ volatile (""); }
#endif

const void *ab_exec_code(size_t *bytes)
{
#ifdef __XTENSA__
    *bytes = ((uintptr_t)exec_end - (uintptr_t)exec + 3) & ~(uintptr_t)3;
    return (const void *)exec;
#else
    *bytes = 0;
    return NULL;
#endif
}

void ab_use_code(ab_mach_t *m, const void *copy)
{
    if (!s_base) return;
    intptr_t by = copy ? (intptr_t)copy - (intptr_t)exec : 0;
    m->exec = (int32_t (*)(ab_mach_t *, int32_t))((intptr_t)exec + by);
    m->code = (const uint8_t *)((intptr_t)s_base + by);
}

/* SREG apart, into the lazy values, and together again. */
static void sreg_apart(ab_mach_t *m)
{
    uint32_t s = m->sreg;
    m->fc = (s & SC) << 8;
    m->fz = !(s & SZ);
    m->fn = (s & SN) << 5;
    m->fv = (s & SS) << 3;
    m->fh = (s & SH) >> 1;
}

static void sreg_whole(ab_mach_t *m)
{
    uint32_t n = (m->fn >> 7) & 1, s = ((m->fv >> 7) ^ (m->fn >> 8)) & 1;
    m->sreg = (uint8_t)((m->sreg & (SI | ST)) | ((m->fc >> 8) & 1) | (uint32_t)(m->fz == 0) << 1 | n << 2 |
                        (n ^ s) << 3 | s << 4 | ((m->fh >> 4) & 1) << 5);
}

/* Until cycle 'lim', or until the program did something the peripherals'
 * plan, or the interrupts, depend on. */
static void interpret(ab_mach_t *m, uint64_t lim)
{
    while (m->cycle < lim) {
        uint8_t s = m->sreg;
        /* S = N ^ V always, but for a program that writes SREG by hand: the
         * lazy values cannot say that, step() can */
        if (likely(!(((s >> 4) ^ (s >> 3) ^ (s >> 2)) & 1))) {
            sreg_apart(m);
            int32_t left = m->exec(m, (int32_t)(lim - m->cycle));
            sreg_whole(m);
            m->cycle = lim - (int64_t)left;
            if (left <= 0) return;
        }
        if (step(m)) return;
    }
}

/* ---------------------------------------------------------------------------
 * The outer loop
 * ------------------------------------------------------------------------ */
void ab_run(ab_mach_t *m, uint32_t cycles)
{
    uint64_t target = m->cycle + cycles;
    while (m->cycle < target) {
        if (m->dirty || m->cycle >= m->next_event) {
            m->dirty = false;
            uint64_t was = m->cycle;
            periph(m);
            /* the watchdog reset the machine and its clock
             * began again: the target is of the other life */
            if (m->cycle < was) return;
        }
        if (m->irq_hold) {
            m->irq_hold = 0;
            interpret(m, m->cycle + 1);
            continue;
        }
        if ((m->sreg & SI) && irq_take(m)) continue;
        if (m->sleeping) {
            uint64_t t = m->next_event < target ? m->next_event : target;
            if (t > m->cycle) {
                m->sleep_cycles += t - m->cycle;
                m->cycle = t;
            }
            continue;
        }
        interpret(m, m->next_event < target ? m->next_event : target);
    }
    audio_to(m, m->cycle);
}

/* ---------------------------------------------------------------------------
 * Loading, reset, the outside
 * ------------------------------------------------------------------------ */
void ab_init(ab_mach_t *m, ab_cold_t *cold, uint8_t *flash, uint32_t *dec)
{
    memset(m, 0, sizeof *m);
    memset(cold, 0, sizeof *cold);
    m->k = cold;
    m->flash = flash;
    m->dec = dec;
    memset(flash, 0xFF, AB_FLASH_BYTES);
    memset(cold->eeprom, 0xFF, sizeof cold->eeprom);
    m->fx_cs_bit = 0x02;
    m->rng = 0x9E3779B9u;
    decode_all(m);
    m->exec = exec;
    m->code = s_base;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int hexb(const char *p)
{
    int h = hexv(p[0]), l = hexv(p[1]);
    return h < 0 || l < 0 ? -1 : h << 4 | l;
}

bool ab_load_hex(ab_mach_t *m, const char *text, size_t len, char *err, size_t errlen)
{
    memset(m->flash, 0xFF, AB_FLASH_BYTES);
    uint32_t base = 0, bytes = 0;
    bool eof = false;
    size_t i = 0;
    int line = 0;
    while (i < len && !eof) {
        while (i < len && text[i] != ':') i++;
        if (i >= len) break;
        line++;
        const char *p = text + i + 1;
        size_t left = len - i - 1;
        if (left < 10) break;
        int n = hexb(p), ah = hexb(p + 2), al = hexb(p + 4), type = hexb(p + 6);
        if (n < 0 || ah < 0 || al < 0 || type < 0 || left < (size_t)(10 + 2 * n)) {
            snprintf(err, errlen, "line %d", line);
            return false;
        }
        uint8_t sum = (uint8_t)(n + ah + al + type);
        uint8_t buf[256];
        for (int k = 0; k < n; k++) {
            int b = hexb(p + 8 + 2 * k);
            if (b < 0) { snprintf(err, errlen, "line %d", line); return false; }
            buf[k] = (uint8_t)b;
            sum = (uint8_t)(sum + b);
        }
        int cs = hexb(p + 8 + 2 * n);
        if (cs < 0 || (uint8_t)(sum + cs) != 0) { snprintf(err, errlen, "checksum, line %d", line); return false; }
        uint32_t addr = base + ((uint32_t)ah << 8 | (uint32_t)al);
        switch (type) {
        case 0:
            for (int k = 0; k < n; k++) {
                if (addr + k < AB_FLASH_BYTES) {
                    m->flash[addr + k] = buf[k];
                    bytes++;
                }
            }
            break;
        case 1: eof = true; break;
        case 2: base = (n >= 2 ? ((uint32_t)buf[0] << 8 | buf[1]) : 0) << 4; break;
        case 4: base = (n >= 2 ? ((uint32_t)buf[0] << 8 | buf[1]) : 0) << 16; break;
        default: break;
        }
        i += 11 + 2 * (size_t)n;
    }
    if (!bytes) {
        snprintf(err, errlen, "no program in the file");
        return false;
    }
    decode_all(m);
    return true;
}

void ab_set_fx(ab_mach_t *m, uint8_t *data, uint32_t size)
{
    m->fx = data;
    m->fx_size = data ? (size > FX_CHIP ? FX_CHIP : size) : 0;
    m->fx_base = FX_CHIP - m->fx_size;
}

/* What a state or a reset does not touch: the caller's memory and hooks. */
static void keep(ab_mach_t *to, const ab_mach_t *from)
{
    to->k = from->k;
    to->flash = from->flash;
    to->dec = from->dec;
    to->exec = from->exec;
    to->code = from->code;
    to->fx = from->fx;
    to->fx_size = from->fx_size;
    to->fx_base = from->fx_base;
    to->uart = from->uart;
    to->uart_ctx = from->uart_ctx;
}

void ab_reset(ab_mach_t *m)
{
    ab_mach_t was;
    keep(&was, m);
    uint8_t cs = m->fx_cs_bit, btn = m->buttons;
    uint32_t seed = m->rng;
    uint64_t cyc = m->cycle;

    memset(m, 0, sizeof *m);
    keep(m, &was);
    memset(m->k->gddram, 0, sizeof m->k->gddram);
    memset(m->k->fr, 0, sizeof m->k->fr);
    memset(m->k->audio, 0, sizeof m->k->audio);
    m->fx_cs_bit = cs;
    m->buttons = btn;
    m->rng = seed ^ (uint32_t)cyc;
    m->sp = AB_RAM_END - 1;
    m->data[PLLFRQ] = 0x04;
    m->data[MCUSR] = 0x01;
    m->t0.dir = m->t1.dir = m->t3.dir = m->t4.dir = 1;
    m->t4.ocr_buf[2] = 0x3FF;
    m->data[OCR4C] = 0xFF;
    oled_reset(m);
    m->next_event = 1;
}

void ab_set_buttons(ab_mach_t *m, uint8_t buttons)
{
    m->buttons = buttons;
}

int ab_display_grab(ab_mach_t *m, ab_screen_t *s)
{
    int n = m->fr_n;
    if (n == 0) {
        memcpy(s->fr[0], m->k->gddram, sizeof m->k->gddram);
        s->n = 1;
    } else {
        for (int i = 0; i < n; i++) memcpy(s->fr[i], m->k->fr[(m->fr_head - 1 - i) & 3], sizeof m->k->gddram);
        s->n = (uint8_t)n;
    }
    s->done = (uint8_t)m->fr_n;
    m->fr_n = 0;
    s->on = m->disp_on;
    s->all_on = m->all_on;
    s->invert = m->invert;
    s->seg_remap = m->seg_remap;
    s->com_flip = m->com_flip;
    s->start_line = m->start_line;
    s->contrast = m->contrast;
    uint8_t pb = m->data[PORTB] | ~m->data[DDRB];
    m->led = (uint8_t)((!(pb & 0x40) ? 1 : 0) | (!(pb & 0x80) ? 2 : 0) | (!(pb & 0x20) ? 4 : 0));
    s->led = m->led;
    return s->done;
}

int ab_screen_render(const ab_screen_t *s, uint8_t *out)
{
    int n = s->n ? s->n : 1;
    if (!s->on) {
        memset(out, 0, AB_W * AB_H);
        return s->done;
    }
    if (s->all_on) {
        memset(out, 255, AB_W * AB_H);
        return s->done;
    }
    /* contrast: the Arduboy's 0xCF is full; 0 is dim but still lit */
    uint32_t k = 64 + (uint32_t)s->contrast * 191 / 0xCF;
    if (k > 255) k = 255;
    uint8_t lvl[5];
    for (int i = 0; i <= n; i++) lvl[i] = (uint8_t)((uint32_t)(i * 255 / n) * k / 255);
    for (int y = 0; y < AB_H; y++) {
        int ry = s->com_flip ? y : AB_H - 1 - y;
        ry = (ry + s->start_line) & 63;
        int page = ry >> 3, bit = ry & 7;
        uint8_t *row = out + y * AB_W;
        for (int x = 0; x < AB_W; x++) {
            int rx = s->seg_remap ? x : AB_W - 1 - x;
            int cnt = 0;
            for (int i = 0; i < n; i++) cnt += (s->fr[i][page * AB_W + rx] >> bit) & 1;
            if (s->invert) cnt = n - cnt;
            row[x] = lvl[cnt];
        }
    }
    return s->done;
}

int ab_display_take(ab_mach_t *m, uint8_t *out)
{
    static ab_screen_t s;
    ab_display_grab(m, &s);
    return ab_screen_render(&s, out);
}

int ab_audio_take(ab_mach_t *m, int16_t *out, int max)
{
    int n = m->audio_n < max ? m->audio_n : max;
    memcpy(out, m->k->audio, (size_t)n * sizeof(int16_t));
    if (n < m->audio_n) memmove(m->k->audio, m->k->audio + n, (size_t)(m->audio_n - n) * sizeof(int16_t));
    m->audio_n -= n;
    return n;
}

/* ---------------------------------------------------------------------------
 * States
 * ------------------------------------------------------------------------ */
typedef struct {
    uint32_t magic;
    uint32_t size;          /* sizeof(ab_mach_t): another build, another layout */
    uint32_t prog;          /* the program's hash                               */
    uint32_t pad;
} st_head_t;

#define ST_MAGIC 0x31534241u   /* "ABS1" */

static uint32_t prog_hash(const ab_mach_t *m)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < AB_FLASH_BYTES; i++) h = (h ^ m->flash[i]) * 16777619u;
    return h;
}

size_t ab_state_size(void)
{
    return sizeof(st_head_t) + sizeof(ab_mach_t) + sizeof(ab_cold_t);
}

void ab_state_save(const ab_mach_t *m, uint8_t *out)
{
    st_head_t h = { ST_MAGIC, (uint32_t)sizeof(ab_mach_t), prog_hash(m), 0 };
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, m, sizeof *m);
    memcpy(out + sizeof h + sizeof *m, m->k, sizeof *m->k);
}

bool ab_state_load(ab_mach_t *m, const uint8_t *in, size_t n)
{
    st_head_t h;
    if (n != ab_state_size()) return false;
    memcpy(&h, in, sizeof h);
    if (h.magic != ST_MAGIC || h.size != sizeof(ab_mach_t) || h.prog != prog_hash(m)) return false;
    /* what belongs to this run, not to the state */
    ab_mach_t was;
    keep(&was, m);
    memcpy(m, in + sizeof h, sizeof *m);
    keep(m, &was);
    /* all but the EEPROM, which is first in the block: its file is newer
     * than any state (the game may have saved after) */
    memcpy((uint8_t *)m->k + AB_EEPROM_BYTES, in + sizeof h + sizeof *m + AB_EEPROM_BYTES,
           sizeof *m->k - AB_EEPROM_BYTES);
    m->eeprom_dirty = false;
    m->fx_dirty = false;
    m->audio_n = 0;
    m->a_acc = 0;
    m->a_last = m->cycle;
    m->dirty = true;
    return true;
}
