/*
 * P4OS - Arduboy: the machine (ab_avr.h has the overview).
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
    OP_WRAP, OP_BRCS, OP_BRCC, OP_BREQ, OP_BRNE,
};

#ifdef AB_PROFILE
uint64_t ab_prof[128];
#endif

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

static void decode_all(ab_mach_t *m)
{
    for (uint32_t i = 0; i < AB_FLASH_WORDS; i++) {
        uint16_t w = m->flash[2 * i] | (uint16_t)m->flash[2 * i + 1] << 8;
        uint32_t j = (i + 1) & (AB_FLASH_WORDS - 1);
        uint16_t w2 = m->flash[2 * j] | (uint16_t)m->flash[2 * j + 1] << 8;
        dop_t o = decode(w, w2);
        /* relative jumps and branches carry their target, as JMP and CALL do */
        if (o.op == OP_RJMP || o.op == OP_RCALL || o.op == OP_BRBS || o.op == OP_BRBC)
            o.b = (uint16_t)((i + 1 + (int16_t)o.b) & (AB_FLASH_WORDS - 1));
        else if (o.op == OP_JMP || o.op == OP_CALL)
            o.b &= AB_FLASH_WORDS - 1;
        /* the branches on C and Z, the most common, get operations of their own */
        if (o.op == OP_BRBS || o.op == OP_BRBC) {
            if (o.a == 0) o.op = o.op == OP_BRBS ? OP_BRCS : OP_BRCC;
            else if (o.a == 1) o.op = o.op == OP_BRBS ? OP_BREQ : OP_BRNE;
        }
        m->dec[i] = (ab_op_t){ NULL, (uint32_t)o.b | (uint32_t)o.op << 16 | (uint32_t)o.a << 24 };
    }
    m->dec[AB_FLASH_WORDS] = (ab_op_t){ NULL, (uint32_t)OP_WRAP << 16 };
    m->dec[AB_FLASH_WORDS + 1] = (ab_op_t){ NULL, (uint32_t)OP_WRAP << 16 };
    m->threaded = false;
}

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
            if (m->audio_n < AB_AUDIO_MAX) m->audio[m->audio_n++] = (int16_t)(s * 120);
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
    memcpy(m->fr[m->fr_head], m->gddram, sizeof m->gddram);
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
    m->gddram[(m->page & 7) * AB_W + (m->col & 127)] = v;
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
        uint8_t old = m->eeprom[addr], d = m->data[EEDR];
        uint8_t nv = mode == 1 ? 0xFF : mode == 2 ? (uint8_t)(old & d) : d;
        if (nv != old) {
            m->eeprom[addr] = nv;
            m->eeprom_dirty = true;
        }
        m->ee_busy_until = m->cycle + (mode == 0 ? 54400 : 28800);  /* 3.4 / 1.8 ms */
        m->ee_mpe_until = 0;
    }
    if (v & 0x01) m->data[EEDR] = m->eeprom[addr];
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
        uint8_t eep[AB_EEPROM_BYTES];
        memcpy(eep, m->eeprom, sizeof eep);
        bool dirty = m->eeprom_dirty;
        ab_reset(m);
        memcpy(m->eeprom, eep, sizeof eep);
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
 * Flags, kept lazily
 *
 * Most instructions set flags and few read them: an ADD is followed by
 * other arithmetic far more often than by a branch on its overflow. So the
 * interpreter keeps SREG in pieces and computes a flag only when it is
 * read:
 *
 *   fc   C, 0 or 1, always current (cheap, and ADC/SBC/ROR read it);
 *   fz   Z is "fz == 0": the last result (CPC/SBC/SBCI or their Z into
 *        the previous one: Z only stays set);
 *   hx   H is bit 4 of hx: d ^ s ^ r of the last add or subtract (the
 *        carry, or borrow, into bit 4);
 *   lz   N, V and S: the kind of the last instruction that set them and
 *        what they need (two bytes, x in bits 0-7 and y in 8-15, the kind
 *        in 16-23): an add or subtract keeps its operands d and s (its
 *        result is d ^ s ^ hx), the others their result; kind 0 means
 *        N, V and S are in sr;
 *   sr   I and T, and N, V, S when lz says so.
 *
 * mat() puts SREG together (IN SREG, a branch on N/V/S, every way out of
 * the interpreter); unpack() takes one apart (OUT SREG, a POP into it).
 * ------------------------------------------------------------------------ */
typedef uint16_t u16a __attribute__((may_alias));

enum { LZ_NONE, LZ_ADD, LZ_SUB, LZ_LOGIC, LZ_INC, LZ_DEC, LZ_SHIFT, LZ_ADIW, LZ_SBIW };

#define LZ(k, x, y) ((uint32_t)(k) << 16 | (uint32_t)(y) << 8 | (uint32_t)(x))

static __attribute__((noinline)) uint32_t nvs_of(uint32_t lz, uint32_t sr, uint32_t hx)
{
    uint32_t k = lz >> 16;
    if (!k) return sr & (SN | SV | SS);
    uint32_t x = lz & 255, y = (lz >> 8) & 255;
    uint32_t r = x, v;
    switch (k) {
    case LZ_ADD: r = (x ^ y ^ hx) & 255; v = (((x ^ r) & (y ^ r)) >> 7) & 1; break;
    case LZ_SUB: r = (x ^ y ^ hx) & 255; v = (((x ^ y) & (x ^ r)) >> 7) & 1; break;
    case LZ_INC:   v = x == 0x80; break;
    case LZ_DEC:   v = x == 0x7F; break;
    case LZ_SHIFT: v = (x >> 7) ^ (y & 1); break;
    case LZ_ADIW:  v = ((~y & x) >> 7) & 1; break;      /* x: the result's high byte, y: the old one's */
    case LZ_SBIW:  v = ((y & ~x) >> 7) & 1; break;
    default:       v = 0; break;                        /* logic, COM */
    }
    uint32_t n = r >> 7;
    return n << 2 | v << 3 | (n ^ v) << 4;
}

static __attribute__((noinline)) uint8_t mat(uint32_t sr, uint32_t fc, uint32_t fz, uint32_t hx, uint32_t lz)
{
    return (uint8_t)((sr & (SI | ST)) | fc | (uint32_t)(fz == 0) << 1 | nvs_of(lz, sr, hx) | ((hx >> 4) & 1) << 5);
}

/* ---------------------------------------------------------------------------
 * The interpreter: runs until cycle 'lim', or until the program touched
 * something that needs the peripherals looked at again.
 *
 * Pre-threaded: each decoded instruction carries its handler's address,
 * and each handler ends by loading the next one's and jumping to it, so a
 * dispatch is three loads and an indirect jump of its own (one per
 * handler, which a branch predictor can learn) and nothing to decode.
 * The program counter is a pointer into the decoded table. SREG (in its
 * lazy pieces) and the cycle budget live in locals; they go back to the
 * machine around every I/O access, which may read or write them.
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

static void exec(ab_mach_t *m, uint64_t lim)
{
    static const void *const T[] = {
        [OP_NOP] = &&L_NOP, [OP_MOVW] = &&L_MOVW, [OP_MULS] = &&L_MULS, [OP_MULSU] = &&L_MULSU,
        [OP_FMUL] = &&L_FMUL, [OP_FMULS] = &&L_FMULS, [OP_FMULSU] = &&L_FMULSU,
        [OP_CPC] = &&L_CPC, [OP_SBC] = &&L_SBC, [OP_ADD] = &&L_ADD, [OP_CPSE] = &&L_CPSE, [OP_CP] = &&L_CP,
        [OP_SUB] = &&L_SUB, [OP_ADC] = &&L_ADC, [OP_AND] = &&L_AND, [OP_EOR] = &&L_EOR, [OP_OR] = &&L_OR,
        [OP_MOV] = &&L_MOV, [OP_CPI] = &&L_CPI, [OP_SBCI] = &&L_SBCI, [OP_SUBI] = &&L_SUBI, [OP_ORI] = &&L_ORI,
        [OP_ANDI] = &&L_ANDI, [OP_LDDY] = &&L_LDDY, [OP_LDDZ] = &&L_LDDZ, [OP_STDY] = &&L_STDY,
        [OP_STDZ] = &&L_STDZ, [OP_LDS] = &&L_LDS, [OP_STS] = &&L_STS,
        [OP_LDZP] = &&L_LDZP, [OP_LDMZ] = &&L_LDMZ, [OP_LPMZ] = &&L_LPMZ, [OP_LPMZP] = &&L_LPMZP,
        [OP_LDYP] = &&L_LDYP, [OP_LDMY] = &&L_LDMY, [OP_LDX] = &&L_LDX, [OP_LDXP] = &&L_LDXP,
        [OP_LDMX] = &&L_LDMX, [OP_POP] = &&L_POP,
        [OP_STZP] = &&L_STZP, [OP_STMZ] = &&L_STMZ, [OP_STYP] = &&L_STYP, [OP_STMY] = &&L_STMY,
        [OP_STX] = &&L_STX, [OP_STXP] = &&L_STXP, [OP_STMX] = &&L_STMX, [OP_PUSH] = &&L_PUSH,
        [OP_COM] = &&L_COM, [OP_NEG] = &&L_NEG, [OP_SWAP] = &&L_SWAP, [OP_INC] = &&L_INC, [OP_ASR] = &&L_ASR,
        [OP_LSR] = &&L_LSR, [OP_ROR] = &&L_ROR, [OP_DEC] = &&L_DEC,
        [OP_BSET] = &&L_BSET, [OP_BCLR] = &&L_BCLR, [OP_SEI] = &&L_SEI, [OP_RET] = &&L_RET,
        [OP_RETI] = &&L_RETI, [OP_SLEEP] = &&L_SLEEP, [OP_WDR] = &&L_WDR, [OP_LPM0] = &&L_LPM0,
        [OP_IJMP] = &&L_IJMP, [OP_ICALL] = &&L_ICALL, [OP_JMP] = &&L_JMP, [OP_CALL] = &&L_CALL,
        [OP_ADIW] = &&L_ADIW, [OP_SBIW] = &&L_SBIW, [OP_CBI] = &&L_CBI, [OP_SBIC] = &&L_SBIC,
        [OP_SBI] = &&L_SBI, [OP_SBIS] = &&L_SBIS, [OP_MUL] = &&L_MUL, [OP_IN] = &&L_IN, [OP_OUT] = &&L_OUT,
        [OP_RJMP] = &&L_RJMP, [OP_RCALL] = &&L_RCALL, [OP_LDI] = &&L_LDI, [OP_BRBS] = &&L_BRBS,
        [OP_BRBC] = &&L_BRBC, [OP_BLD] = &&L_BLD, [OP_BST] = &&L_BST, [OP_SBRC] = &&L_SBRC,
        [OP_SBRS] = &&L_SBRS, [OP_WRAP] = &&L_WRAP,
        [OP_BRCS] = &&L_BRCS, [OP_BRCC] = &&L_BRCC, [OP_BREQ] = &&L_BREQ, [OP_BRNE] = &&L_BRNE,
    };
    ab_op_t *const dec = m->dec;
    if (!m->threaded) {
        for (uint32_t i = 0; i < AB_FLASH_WORDS + 2; i++) dec[i].h = T[(dec[i].w >> 16) & 0xFF];
        m->threaded = true;
    }
    uint8_t *const R = m->data;
    const uint8_t *const fl = m->flash;
    const ab_op_t *p = dec + m->pc;
    int32_t c = (int32_t)(lim - m->cycle);
    const uint64_t end = lim;
    uint32_t w;

    /* SREG in pieces */
    uint32_t sr = m->sreg, fc = sr & SC, fz = (sr & SZ) ? 0 : 1, hx = (sr & SH) ? 0x10 : 0, lz = 0;

#define PC()     ((uint32_t)(p - dec))
#define GO(t)    (p = dec + ((t) & (AB_FLASH_WORDS - 1)))
/* a target the decoder computed: always inside the program */
#define GOT()    (p = dec + (w & 0xFFFF))
#define UNPACK(v) do { sr = (v); fc = sr & SC; fz = (sr & SZ) ? 0 : 1; hx = (sr & SH) ? 0x10 : 0; lz = 0; } while (0)
/* around an access that may reach the peripherals: they want the time
 * and where the program is; SREG only if it is the one touched (data
 * address 0x5F), which LOAD and STORE do here */
#define IO_IN()  do { m->cycle = end - (int64_t)c; m->pc = PC(); } while (0)
#define IO_OUT() do { } while (0)
#ifdef AB_PROFILE
#define NEXT()   do { if (c <= 0) goto out; w = p->w; ab_prof[(w >> 16) & 0xFF]++; goto *p->h; } while (0)
#else
#define NEXT()   do { if (c <= 0) goto out; w = p->w; goto *p->h; } while (0)
#endif
#define STOP()   do { if (m->brk) { m->brk = false; goto out; } } while (0)
#define SKIP()   do { uint32_t n2 = two_words((uint8_t)(p[1].w >> 16)) ? 2 : 1; p += 1 + n2; c -= (int32_t)(1 + n2); } while (0)
#define RAM(a)   ((uint16_t)((a) - 0x100) < (uint16_t)(AB_RAM_END - 0x100))
/* the register pairs, read and written as the halfwords they are (the
 * machine is little-endian like the AVR, and data[] is aligned) */
#define W16(i)   (*(u16a *)(R + (i)))
#define XR()     ((uint32_t)W16(26))
#define YR()     ((uint32_t)W16(28))
#define ZR()     ((uint32_t)W16(30))
#define SETW(i, v) (W16(i) = (uint16_t)(v))
/* an address past 0xFFFF (Y + q) fails the RAM test and wraps in rd() */
#define LOAD(dst, a) do { uint32_t aa = (a); if (aa - 0x100u < (uint32_t)(AB_RAM_END - 0x100)) (dst) = R[aa]; \
                          else if ((uint16_t)aa == SREG) (dst) = mat(sr, fc, fz, hx, lz); \
                          else { IO_IN(); (dst) = rd(m, (uint16_t)aa); } } while (0)
#define STORE(a, v) do { uint32_t aa = (a); if (aa - 0x100u < (uint32_t)(AB_RAM_END - 0x100)) R[aa] = (v); \
                         else if ((uint16_t)aa == SREG) { UNPACK(v); m->brk = true; STOP(); } \
                         else { IO_IN(); wr_data(m, (uint16_t)aa, (v)); STOP(); } } while (0)
#define OA       (w >> 24)
#define OB       (w & 0xFFFF)
#define OB8      (w & 0xFF)
#define OPC      ((w >> 16) & 0xFF)
/* the flags of an add (sum = d + s + carry, before masking) and a subtract */
#define F_ADD(d, s, sum) do { uint32_t r_ = (sum) & 255; fc = ((sum) >> 8) & 1; fz = r_; hx = (d) ^ (s) ^ r_; \
                              lz = LZ(LZ_ADD, d, s); } while (0)
#define F_SUB(d, s, dif) do { uint32_t r_ = (dif) & 255; fc = ((dif) >> 8) & 1; fz = r_; hx = (d) ^ (s) ^ r_; \
                              lz = LZ(LZ_SUB, d, s); } while (0)
#define F_SBC(d, s, dif) do { uint32_t r_ = (dif) & 255; fc = ((dif) >> 8) & 1; fz |= r_; hx = (d) ^ (s) ^ r_; \
                              lz = LZ(LZ_SUB, d, s); } while (0)
#define F_LOGIC(r) do { fz = (r); lz = LZ(LZ_LOGIC, (r), 0); } while (0)

    NEXT();

L_NOP: p++; c--; NEXT();
L_MOVW: W16(OA) = W16(OB8); p++; c--; NEXT();
L_MUL: {
    uint32_t r = (uint32_t)R[OA] * R[OB8];
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fc = (r >> 15) & 1; fz = r;
    p++; c -= 2; NEXT();
}
L_MULS: {
    uint32_t r = (uint16_t)((int8_t)R[OA] * (int8_t)R[OB8]);
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fc = r >> 15; fz = r;
    p++; c -= 2; NEXT();
}
L_MULSU: {
    uint32_t r = (uint16_t)((int8_t)R[OA] * (uint8_t)R[OB8]);
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fc = r >> 15; fz = r;
    p++; c -= 2; NEXT();
}
L_FMUL: {
    uint32_t r = (uint32_t)R[OA] * R[OB8];
    fc = (r >> 15) & 1; r = (r << 1) & 0xFFFF;
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fz = r;
    p++; c -= 2; NEXT();
}
L_FMULS: {
    uint32_t r = (uint16_t)((int8_t)R[OA] * (int8_t)R[OB8]);
    fc = r >> 15; r = (r << 1) & 0xFFFF;
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fz = r;
    p++; c -= 2; NEXT();
}
L_FMULSU: {
    uint32_t r = (uint16_t)((int8_t)R[OA] * (uint8_t)R[OB8]);
    fc = r >> 15; r = (r << 1) & 0xFFFF;
    R[0] = (uint8_t)r; R[1] = (uint8_t)(r >> 8);
    fz = r;
    p++; c -= 2; NEXT();
}
L_ADD: { uint32_t a = OA, d = R[a], s = R[OB8], t = d + s; R[a] = (uint8_t)t; F_ADD(d, s, t); p++; c--; NEXT(); }
L_ADC: { uint32_t a = OA, d = R[a], s = R[OB8], t = d + s + fc; R[a] = (uint8_t)t; F_ADD(d, s, t); p++; c--; NEXT(); }
L_SUB: { uint32_t a = OA, d = R[a], s = R[OB8], t = d - s; R[a] = (uint8_t)t; F_SUB(d, s, t); p++; c--; NEXT(); }
L_SBC: { uint32_t a = OA, d = R[a], s = R[OB8], t = d - s - fc; R[a] = (uint8_t)t; F_SBC(d, s, t); p++; c--; NEXT(); }
L_CP:  { uint32_t d = R[OA], s = R[OB8], t = d - s; F_SUB(d, s, t); p++; c--; NEXT(); }
L_CPC: { uint32_t d = R[OA], s = R[OB8], t = d - s - fc; F_SBC(d, s, t); p++; c--; NEXT(); }
L_CPSE: if (R[OA] == R[OB8]) SKIP(); else { p++; c--; } NEXT();
L_AND: { uint32_t a = OA, r = R[a] & R[OB8]; R[a] = (uint8_t)r; F_LOGIC(r); p++; c--; NEXT(); }
L_EOR: { uint32_t a = OA, r = R[a] ^ R[OB8]; R[a] = (uint8_t)r; F_LOGIC(r); p++; c--; NEXT(); }
L_OR:  { uint32_t a = OA, r = R[a] | R[OB8]; R[a] = (uint8_t)r; F_LOGIC(r); p++; c--; NEXT(); }
L_MOV: R[OA] = R[OB8]; p++; c--; NEXT();
L_CPI:  { uint32_t d = R[OA], s = OB8, t = d - s; F_SUB(d, s, t); p++; c--; NEXT(); }
L_SUBI: { uint32_t a = OA, d = R[a], s = OB8, t = d - s; R[a] = (uint8_t)t; F_SUB(d, s, t); p++; c--; NEXT(); }
L_SBCI: { uint32_t a = OA, d = R[a], s = OB8, t = d - s - fc; R[a] = (uint8_t)t; F_SBC(d, s, t); p++; c--; NEXT(); }
L_ORI:  { uint32_t a = OA, r = R[a] | OB8; R[a] = (uint8_t)r; F_LOGIC(r); p++; c--; NEXT(); }
L_ANDI: { uint32_t a = OA, r = R[a] & OB8; R[a] = (uint8_t)r; F_LOGIC(r); p++; c--; NEXT(); }
L_LDI: R[OA] = (uint8_t)OB8; p++; c--; NEXT();

L_LDDY: c -= 2; p++; LOAD(R[OA], YR() + OB8); NEXT();
L_LDDZ: c -= 2; p++; LOAD(R[OA], ZR() + OB8); NEXT();
L_STDY: c -= 2; p++; STORE(YR() + OB8, R[OA]); NEXT();
L_STDZ: c -= 2; p++; STORE(ZR() + OB8, R[OA]); NEXT();
L_LDS: c -= 2; p += 2; LOAD(R[OA], OB); NEXT();
L_STS: c -= 2; p += 2; STORE(OB, R[OA]); NEXT();
L_LDX:  c -= 2; p++; LOAD(R[OA], XR()); NEXT();
L_LDXP: { uint16_t a = XR(); c -= 2; p++; SETW(26, a + 1); LOAD(R[OA], a); NEXT(); }
L_LDMX: { uint16_t a = (uint16_t)(XR() - 1); c -= 2; p++; SETW(26, a); LOAD(R[OA], a); NEXT(); }
L_LDYP: { uint16_t a = YR(); c -= 2; p++; SETW(28, a + 1); LOAD(R[OA], a); NEXT(); }
L_LDMY: { uint16_t a = (uint16_t)(YR() - 1); c -= 2; p++; SETW(28, a); LOAD(R[OA], a); NEXT(); }
L_LDZP: { uint16_t a = ZR(); c -= 2; p++; SETW(30, a + 1); LOAD(R[OA], a); NEXT(); }
L_LDMZ: { uint16_t a = (uint16_t)(ZR() - 1); c -= 2; p++; SETW(30, a); LOAD(R[OA], a); NEXT(); }
L_STX:  { uint8_t v = R[OA]; c -= 2; p++; STORE(XR(), v); NEXT(); }
L_STXP: { uint16_t a = XR(); uint8_t v = R[OA]; c -= 2; p++; SETW(26, a + 1); STORE(a, v); NEXT(); }
L_STMX: { uint16_t a = (uint16_t)(XR() - 1); uint8_t v = R[OA]; c -= 2; p++; SETW(26, a); STORE(a, v); NEXT(); }
L_STYP: { uint16_t a = YR(); uint8_t v = R[OA]; c -= 2; p++; SETW(28, a + 1); STORE(a, v); NEXT(); }
L_STMY: { uint16_t a = (uint16_t)(YR() - 1); uint8_t v = R[OA]; c -= 2; p++; SETW(28, a); STORE(a, v); NEXT(); }
L_STZP: { uint16_t a = ZR(); uint8_t v = R[OA]; c -= 2; p++; SETW(30, a + 1); STORE(a, v); NEXT(); }
L_STMZ: { uint16_t a = (uint16_t)(ZR() - 1); uint8_t v = R[OA]; c -= 2; p++; SETW(30, a); STORE(a, v); NEXT(); }
L_LPMZ: R[OA] = fl[ZR() & (AB_FLASH_BYTES - 1)]; p++; c -= 3; NEXT();
L_LPMZP: { uint16_t z = ZR(); R[OA] = fl[z & (AB_FLASH_BYTES - 1)]; SETW(30, z + 1); p++; c -= 3; NEXT(); }
L_LPM0: R[0] = fl[ZR() & (AB_FLASH_BYTES - 1)]; p++; c -= 3; NEXT();
L_PUSH: {
    uint16_t sp = m->sp;
    c -= 2; p++;
    m->sp = (uint16_t)(sp - 1);
    STORE(sp, R[OA]);
    NEXT();
}
L_POP: {
    uint16_t sp = (uint16_t)(m->sp + 1);
    m->sp = sp;
    c -= 2; p++;
    LOAD(R[OA], sp);
    NEXT();
}

L_COM: { uint32_t a = OA, r = (uint8_t)~R[a]; R[a] = (uint8_t)r; F_LOGIC(r); fc = 1; p++; c--; NEXT(); }
L_NEG: { uint32_t a = OA, d = R[a], t = 0u - d; R[a] = (uint8_t)t; F_SUB(0u, d, t); p++; c--; NEXT(); }
L_SWAP: { uint32_t a = OA, d = R[a]; R[a] = (uint8_t)((d << 4) | (d >> 4)); p++; c--; NEXT(); }
L_INC: { uint32_t a = OA, r = (uint8_t)(R[a] + 1); R[a] = (uint8_t)r; fz = r; lz = LZ(LZ_INC, r, 0); p++; c--; NEXT(); }
L_DEC: { uint32_t a = OA, r = (uint8_t)(R[a] - 1); R[a] = (uint8_t)r; fz = r; lz = LZ(LZ_DEC, r, 0); p++; c--; NEXT(); }
L_ASR: { uint32_t a = OA, d = R[a], r = (d >> 1) | (d & 0x80); R[a] = (uint8_t)r; fc = d & 1; fz = r; lz = LZ(LZ_SHIFT, r, fc); p++; c--; NEXT(); }
L_LSR: { uint32_t a = OA, d = R[a], r = d >> 1; R[a] = (uint8_t)r; fc = d & 1; fz = r; lz = LZ(LZ_SHIFT, r, fc); p++; c--; NEXT(); }
L_ROR: { uint32_t a = OA, d = R[a], r = (d >> 1) | (fc << 7); R[a] = (uint8_t)r; fc = d & 1; fz = r; lz = LZ(LZ_SHIFT, r, fc); p++; c--; NEXT(); }
L_BSET:
L_BCLR: {
    uint32_t bit = OA;
    bool set = OPC == OP_BSET;
    switch (bit) {
    case 0: fc = set; break;
    case 1: fz = !set; break;
    case 5:
        /* an add's N and V are recovered through hx: settle them first */
        sr = (sr & ~(uint32_t)(SN | SV | SS)) | nvs_of(lz, sr, hx);
        lz = 0;
        hx = set ? 0x10 : 0;
        break;
    case 2: case 3: case 4:
        sr = (sr & ~(uint32_t)(SN | SV | SS)) | nvs_of(lz, sr, hx);
        lz = 0;
        /* fall through */
    default:
        if (set) sr |= 1u << bit; else sr &= ~(1u << bit);
        break;
    }
    p++; c--; NEXT();
}
L_SEI:
    p++; c--;
    if (!(sr & SI)) {
        sr |= SI;
        /* an interrupt waiting: it comes after the next instruction */
        if (irq_pending(m)) { m->irq_hold = 1; goto out; }
    }
    NEXT();
L_RET: {
    uint16_t sp = m->sp;
    uint8_t hi, lo;
    LOAD(hi, (uint16_t)(sp + 1));
    LOAD(lo, (uint16_t)(sp + 2));
    m->sp = (uint16_t)(sp + 2);
    GO((uint32_t)hi << 8 | lo);
    c -= 4;
    NEXT();
}
L_RETI: {
    uint16_t sp = m->sp;
    uint8_t hi, lo;
    LOAD(hi, (uint16_t)(sp + 1));
    LOAD(lo, (uint16_t)(sp + 2));
    m->sp = (uint16_t)(sp + 2);
    GO((uint32_t)hi << 8 | lo);
    c -= 4;
    sr |= SI;
    if (irq_pending(m)) { m->irq_hold = 1; goto out; }
    NEXT();
}
L_SLEEP:
    p++; c--;
    if (R[SMCR] & 1) { m->sleeping = true; goto out; }
    NEXT();
L_WDR:
    p++; c--;
    if (m->wdt_due) { IO_IN(); wdt_arm(m); m->dirty = true; }
    NEXT();
L_IJMP: GO(ZR()); c -= 2; NEXT();
L_ICALL: {
    uint16_t sp = m->sp, ret = (uint16_t)(PC() + 1);
    if (RAM(sp) && RAM(sp - 1)) { R[sp] = (uint8_t)ret; R[sp - 1] = (uint8_t)(ret >> 8); m->sp = (uint16_t)(sp - 2); }
    else { IO_IN(); push16(m, ret); IO_OUT(); }
    GO(ZR()); c -= 3; NEXT();
}
L_JMP: GOT(); c -= 3; NEXT();
L_CALL: {
    uint16_t sp = m->sp, ret = (uint16_t)(PC() + 2);
    if (RAM(sp) && RAM(sp - 1)) { R[sp] = (uint8_t)ret; R[sp - 1] = (uint8_t)(ret >> 8); m->sp = (uint16_t)(sp - 2); }
    else { IO_IN(); push16(m, ret); IO_OUT(); }
    GOT(); c -= 4; NEXT();
}
L_RJMP: GOT(); c -= 2; NEXT();
L_RCALL: {
    uint16_t sp = m->sp, ret = (uint16_t)(PC() + 1);
    if (RAM(sp) && RAM(sp - 1)) { R[sp] = (uint8_t)ret; R[sp - 1] = (uint8_t)(ret >> 8); m->sp = (uint16_t)(sp - 2); }
    else { IO_IN(); push16(m, ret); IO_OUT(); }
    GOT(); c -= 3; NEXT();
}
L_ADIW: {
    uint32_t a = OA, wv = W16(a), r = (wv + OB8) & 0xFFFF;
    W16(a) = (uint16_t)r;
    fc = ((~r & wv) >> 15) & 1; fz = r; lz = LZ(LZ_ADIW, r >> 8, wv >> 8);
    p++; c -= 2; NEXT();
}
L_SBIW: {
    uint32_t a = OA, wv = W16(a), r = (wv - OB8) & 0xFFFF;
    W16(a) = (uint16_t)r;
    fc = ((r & ~wv) >> 15) & 1; fz = r; lz = LZ(LZ_SBIW, r >> 8, wv >> 8);
    p++; c -= 2; NEXT();
}
L_CBI:
L_SBI: {
    uint16_t a = (uint16_t)(OA + 0x20);
    uint8_t bit = (uint8_t)(1u << OB8);
    bool set = OPC == OP_SBI;
    c -= 2; p++;
    IO_IN();
    if (a == PINB || a == PINC || a == PIND || a == PINE || a == PINF ||
        a == TIFR0 || a == TIFR1 || a == TIFR3 || a == TIFR4) {
        if (set) io_write(m, a, bit);          /* a one toggles a port, or clears a flag */
    } else {
        uint8_t v = io_read(m, a);
        io_write(m, a, set ? (uint8_t)(v | bit) : (uint8_t)(v & ~bit));
    }
    IO_OUT();
    STOP();
    NEXT();
}
L_SBIC:
L_SBIS: {
    IO_IN();
    uint8_t v = io_read(m, (uint16_t)(OA + 0x20));
    IO_OUT();
    bool set = (v >> OB8) & 1;
    if (set == (OPC == OP_SBIS)) SKIP(); else { p++; c--; }
    NEXT();
}
L_IN: {
    uint32_t a = OB8;
    c--; p++;
    if (a == 0x3F) R[OA] = mat(sr, fc, fz, hx, lz);
    else if (a == 0x3D) R[OA] = (uint8_t)m->sp;
    else if (a == 0x3E) R[OA] = (uint8_t)(m->sp >> 8);
    else {
        /* waiting for the SPI (in SPSR; sbrs 7; rjmp back): the time the byte
         * still takes goes by at once, the loop sees it done the first time */
#ifndef AB_NO_SPI_FF
        if (a == SPSR - 0x20 && m->spi_busy) {
            uint64_t now = end - (int64_t)c;
            if (now < m->spi_done) c -= (int32_t)(m->spi_done - now);
        }
#endif
        IO_IN();
        R[OA] = io_read(m, (uint16_t)(a + 0x20));
        IO_OUT();
    }
    NEXT();
}
L_OUT: {
    uint32_t a = OB8;
    c--; p++;
    if (a == 0x3F) {
        uint32_t was = sr;
        UNPACK(R[OA]);
        if (!(was & SI) && (sr & SI) && irq_pending(m)) { m->irq_hold = 1; goto out; }
    } else if (a == 0x3D) {
        m->sp = (uint16_t)((m->sp & 0xFF00) | R[OA]);
    } else if (a == 0x3E) {
        m->sp = (uint16_t)((m->sp & 0x00FF) | (uint16_t)R[OA] << 8);
    } else {
        IO_IN();
        io_write(m, (uint16_t)(a + 0x20), R[OA]);
        IO_OUT();
        STOP();
    }
    NEXT();
}
L_BREQ: if (fz == 0) { GOT(); c -= 2; } else { p++; c--; } NEXT();
L_BRNE: if (fz != 0) { GOT(); c -= 2; } else { p++; c--; } NEXT();
L_BRCS: if (fc) { GOT(); c -= 2; } else { p++; c--; } NEXT();
L_BRCC: if (!fc) { GOT(); c -= 2; } else { p++; c--; } NEXT();
L_BRBS:
L_BRBC: {
    uint32_t s = OA, f;
    switch (s) {
    case 2: case 3: case 4: f = (nvs_of(lz, sr, hx) >> s) & 1; break;
    case 5: f = (hx >> 4) & 1; break;
    default: f = (sr >> s) & 1; break;              /* T, I (C and Z have their own) */
    }
    if (f == (OPC == OP_BRBS)) { GOT(); c -= 2; } else { p++; c--; }
    NEXT();
}
L_BLD: {
    uint32_t a = OA;
    if (sr & ST) R[a] |= (uint8_t)(1u << OB8); else R[a] &= (uint8_t)~(1u << OB8);
    p++; c--; NEXT();
}
L_BST:
    if ((R[OA] >> OB8) & 1) sr |= ST; else sr &= ~(uint32_t)ST;
    p++; c--; NEXT();
L_SBRC: if (!((R[OA] >> OB8) & 1)) SKIP(); else { p++; c--; } NEXT();
L_SBRS: if ((R[OA] >> OB8) & 1) SKIP(); else { p++; c--; } NEXT();
L_WRAP: p = dec; c--; NEXT();

out:
    m->pc = PC();
    m->sreg = mat(sr, fc, fz, hx, lz);
    m->cycle = end - (int64_t)c;
#undef IO_IN
#undef IO_OUT
#undef NEXT
#undef STOP
#undef SKIP
#undef LOAD
#undef STORE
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
            /* the one change to P4OS's file: the watchdog reset the machine and its clock
             * began again: the target is of the other life */
            if (m->cycle < was) return;
        }
        if (m->irq_hold) {
            m->irq_hold = 0;
            exec(m, m->cycle + 1);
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
        exec(m, m->next_event < target ? m->next_event : target);
    }
    audio_to(m, m->cycle);
}

/* ---------------------------------------------------------------------------
 * Loading, reset, the outside
 * ------------------------------------------------------------------------ */
void ab_init(ab_mach_t *m, uint8_t *flash, ab_op_t *dec)
{
    memset(m, 0, sizeof *m);
    m->flash = flash;
    m->dec = dec;
    memset(flash, 0xFF, AB_FLASH_BYTES);
    memset(m->eeprom, 0xFF, sizeof m->eeprom);
    m->fx_cs_bit = 0x02;
    m->rng = 0x9E3779B9u;
    decode_all(m);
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

void ab_reset(ab_mach_t *m)
{
    uint8_t *flash = m->flash;
    ab_op_t *dec = m->dec;
    uint8_t eep[AB_EEPROM_BYTES];
    memcpy(eep, m->eeprom, sizeof eep);
    uint8_t *fx = m->fx;
    uint32_t fxs = m->fx_size, fxb = m->fx_base;
    uint8_t cs = m->fx_cs_bit, btn = m->buttons;
    uint32_t seed = m->rng;
    uint64_t cyc = m->cycle;
    void (*uart)(void *, uint8_t) = m->uart;
    void *uctx = m->uart_ctx;

    memset(m, 0, sizeof *m);
    m->flash = flash;
    m->dec = dec;
    memcpy(m->eeprom, eep, sizeof eep);
    m->fx = fx;
    m->fx_size = fxs;
    m->fx_base = fxb;
    m->fx_cs_bit = cs;
    m->buttons = btn;
    m->rng = seed ^ (uint32_t)cyc;
    m->uart = uart;
    m->uart_ctx = uctx;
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
        memcpy(s->fr[0], m->gddram, sizeof m->gddram);
        s->n = 1;
    } else {
        for (int i = 0; i < n; i++) memcpy(s->fr[i], m->fr[(m->fr_head - 1 - i) & 3], sizeof m->gddram);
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
    memcpy(out, m->audio, (size_t)n * sizeof(int16_t));
    if (n < m->audio_n) memmove(m->audio, m->audio + n, (size_t)(m->audio_n - n) * sizeof(int16_t));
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
    return sizeof(st_head_t) + sizeof(ab_mach_t);
}

void ab_state_save(const ab_mach_t *m, uint8_t *out)
{
    st_head_t h = { ST_MAGIC, (uint32_t)sizeof(ab_mach_t), prog_hash(m), 0 };
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, m, sizeof *m);
}

bool ab_state_load(ab_mach_t *m, const uint8_t *in, size_t n)
{
    st_head_t h;
    if (n != ab_state_size()) return false;
    memcpy(&h, in, sizeof h);
    if (h.magic != ST_MAGIC || h.size != sizeof(ab_mach_t) || h.prog != prog_hash(m)) return false;
    /* what belongs to this run, not to the state */
    uint8_t *flash = m->flash, *fx = m->fx;
    ab_op_t *dec = m->dec;
    uint32_t fxs = m->fx_size, fxb = m->fx_base;
    void (*uart)(void *, uint8_t) = m->uart;
    void *uctx = m->uart_ctx;
    uint8_t eep[AB_EEPROM_BYTES];
    memcpy(eep, m->eeprom, sizeof eep);
    memcpy(m, in + sizeof h, sizeof *m);
    m->flash = flash;
    m->dec = dec;
    m->fx = fx;
    m->fx_size = fxs;
    m->fx_base = fxb;
    m->uart = uart;
    m->uart_ctx = uctx;
    /* the EEPROM file is newer than any state: the game may have saved after */
    memcpy(m->eeprom, eep, sizeof eep);
    m->eeprom_dirty = false;
    m->audio_n = 0;
    m->a_acc = 0;
    m->a_last = m->cycle;
    m->dirty = true;
    m->threaded = false;            /* the handlers' addresses are this run's */
    return true;
}
