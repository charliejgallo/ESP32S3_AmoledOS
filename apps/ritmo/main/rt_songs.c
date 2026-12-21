/*
 * RITMO - the five songs
 *
 * All of them composed for this app (2026-12-21): melodies, bass lines and
 * drums are our own, no tune or version of anyone else's.
 *
 * The notation, one bar of sixteen steps (sixteenths) per string:
 *
 *   lead and bass  '.' silence   '-' the note before goes on
 *                  '0'..'9', 'A'..'F' a degree of the song's scale, 0 to 15
 *                  (seven to the octave); 'u' 'v' 'w' are -3, -2, -1.
 *                  The lead counts from the song's root, the bass two
 *                  octaves lower and from the bar's chord.
 *   drums          'k' kick  's' snare  'h' closed hat  'o' open hat
 *                  'K' kick+hat  'S' snare+hat  'X' kick+snare  'c' crash+kick
 *
 * The arrangement is a bar after another, five characters each: the lead
 * pattern ('.' none), the bass, the drums, the chord (a degree of the scale:
 * the bass and the arpeggio build on it) and the arpeggio: '0' none, '1'
 * sixteenths, '2' eighths, '3' a held chord. '|' starts a section, which the
 * note maps use for their double notes.
 */
#include "rt_song.h"

#include <stddef.h>

#define N(a) (uint8_t)(sizeof(a) / sizeof((a)[0]))

/* ---- Brillo: C major, 96 --------------------------------------------- */

static const char *const BR_LEAD[] = {
    "4---4-2-0---2---",     /* 0 */
    "5---5-4-2---0---",     /* 1 */
    "3---5-7-5---3-2-",     /* 2 */
    "4---6-8-6---4---",     /* 3 */
    "7---4-2-4-5-4---",     /* 4 */
    "2-2-0-2-5---4---",     /* 5 */
    "5-3-5-7-9---7---",     /* 6 */
    "8---7-6-4-------",     /* 7 */
    "7---------------",     /* 8 */
    "3-2-3-5-7---5---",     /* 9 */
    "6-4-6-8-B---8---",     /* a */
    "9---8-6-4---2---",     /* b */
    "5-7-9-7-5---4-2-",     /* c */
    "7-9-B-9-7-------",     /* d */
};
static const char *const BR_BASS[] = {
    "0-------4-------",
    "0---0---4---0---",
    "0-0-4-0-7-0-4-0-",
};
static const char *const BR_DRUM[] = {
    "k.......k.......",
    "k...s...k...s...",
    "k.h.s.h.k.h.s.hh",
    "k.h.s.h.k.s.s.ss",
    "c...............",
};

/* ---- Marea: D dorian, 110 -------------------------------------------- */

static const char *const MA_LEAD[] = {
    "4--2--0-2-4-----",     /* 0 */
    "3--5--7-5-3-----",     /* 1 */
    "4--2--0-2-4-5-4-",     /* 2 */
    "6--4--1-2-1-----",     /* 3 */
    "7---6-4---2-4---",     /* 4 */
    "8---7-5---3-5---",     /* 5 */
    "9-8-7-4---7-----",     /* 6 */
    "6-4-6-8-6-------",     /* 7 */
    "9---7---4-2-0---",     /* 8 */
    "8---6---4-1-6---",     /* 9 */
    "7---5---3-5-7-8-",     /* a */
    "4-------5---7---",     /* b */
    "7---------------",     /* c */
};
static const char *const MA_BASS[] = {
    "0..0..0.0..7.0..",
    "0-.0-.4.0-.7.6.4",
    "0-------0-------",
};
static const char *const MA_DRUM[] = {
    "h.h.h.h.h.h.h.hh",
    "k...s..kk...s...",
    "K.h.S.h.K.hKS.h.",
    "K.h.S.h.k.s.ssss",
    "c...............",
};

/* ---- Cometa: A minor, 128 -------------------------------------------- */

static const char *const CO_LEAD[] = {
    "4-7-4-2-4-7-9-7-",     /* 0 */
    "5-7-5-2-5-7-9-7-",     /* 1 */
    "4-6-4-2-4-6-9-6-",     /* 2 */
    "3-6-3-1-3-6-8-6-",     /* 3 */
    "7---------9-7---",     /* 4 */
    "5-------7---9---",     /* 5 */
    "B-------9---7---",     /* 6 */
    "A---9---8---6---",     /* 7 */
    "7---------------",     /* 8 */
    "4.......7.......",     /* 9 */
};
static const char *const CO_BASS[] = {
    "0.0.0.0.0.0.7.0.",
    "0.7.0.7.0.7.0.7.",
};
static const char *const CO_DRUM[] = {
    "k.h.S.h.k.k.S.h.",
    "k.o.X.o.k.o.X.o.",
    "k.h.s.h.s.s.ssss",
    "k...k...k...k...",
    "c...............",
};

/* ---- Latido: E minor, 140 -------------------------------------------- */

static const char *const LA_LEAD[] = {
    "7.7.6.7...4.2.4.",     /* 0 */
    "6.6.3.6...3.1.3.",     /* 1 */
    "5.5.4.5...2.0.2.",     /* 2 */
    "6.6.7.8---6-----",     /* 3 */
    "9---7---B---9-7-",     /* 4 */
    "8---6---A---8-6-",     /* 5 */
    "7---5---9---7-5-",     /* 6 */
    "6-7-8-A-B-------",     /* 7 */
    "7---------------",     /* 8 */
    "7...7...7.6.4...",     /* 9 */
};
static const char *const LA_BASS[] = {
    "0.0..0.00.0..7.0",
    "0-0-7-0-0-0-7-6-",
};
static const char *const LA_DRUM[] = {
    "k.h.s.hkk.h.s.h.",
    "K.hkS.hKK.hkS.hh",
    "k.s.s.s.ssssssss",
    "k.......s.......",
    "c...............",
};

/* ---- Vertigo: F# phrygian, 160 --------------------------------------- */

static const char *const VE_LEAD[] = {
    "7.4.2.4.7.4.2.4.",     /* 0 */
    "8.5.3.5.8.5.3.5.",     /* 1 */
    "7.4.2.4.9.7.4.2.",     /* 2 */
    "6.3.1.3.6.8.9.A.",     /* 3 */
    "B---9-7-B---C-B-",     /* 4 */
    "C---A-8-C---E-C-",     /* 5 */
    "B-9-7-4-B-9-7-9-",     /* 6 */
    "A-8-6-8-A---8---",     /* 7 */
    "7---------------",     /* 8 */
    "4567898765432101",     /* 9 */
    "7-------6-------",     /* a */
    "8-------9-------",     /* b */
};
static const char *const VE_BASS[] = {
    "0.0.0.0.0.0.0.0.",
    "0.0.7.0.0.0.6.7.",
};
static const char *const VE_DRUM[] = {
    "k.h.S.h.k.k.S.h.",
    "K.hkS.hkK.hkS.hS",
    "S.S.S.S.SSSSSSSS",
    "k...k...k...k.h.",
    "c...............",
};

enum { SC_MAJOR, SC_DORIAN, SC_MINOR, SC_PHRYGIAN };

const rt_song_def_t RT_SONG_DEFS[RT_SONGS] = {
    { "Brillo", 96, 72, SC_MAJOR, 0x39F0FF,
      BR_LEAD, N(BR_LEAD), BR_BASS, N(BR_BASS), BR_DRUM, N(BR_DRUM),
      "|.0003 .0053"
      "|01100 11150 21130 31140 42102 52152 62132 72342"
      "|02201 12251 22231 32241 42201 52251 62231 72341"
      "|92231 a2241 b2221 c2251 92231 a2241 d2201 82301"
      "|01100 11150 71140 80403" },
    { "Marea", 110, 74, SC_DORIAN, 0x4DFFB0,
      MA_LEAD, N(MA_LEAD), MA_BASS, N(MA_BASS), MA_DRUM, N(MA_DRUM),
      "|.2003 .2033 .0003 .0363"
      "|00100 10130 20100 30160 40100 50130 60100 70360"
      "|81221 91261 a1231 b1241 81221 91261 a1231 b1341"
      "|00201 10231 20201 30261 40201 50231 60201 70361"
      "|00102 10132 40102 c2403" },
    { "Cometa", 128, 69, SC_MINOR, 0xFFB12E,
      CO_LEAD, N(CO_LEAD), CO_BASS, N(CO_BASS), CO_DRUM, N(CO_DRUM),
      "|.0300 .0350 .0021 .0261"
      "|00000 10050 20020 30060 00001 10051 20021 30261"
      "|41102 51152 61122 71162 41102 51152 61122 71262"
      "|90300 90350 90300 90250"
      "|00001 10051 20021 30061 00001 10051 20021 30261"
      "|41102 51152 61122 71162 41102 51152 61122 81102"
      "|.0403" },
    { "Latido", 140, 76, SC_MINOR, 0xFF3B8E,
      LA_LEAD, N(LA_LEAD), LA_BASS, N(LA_BASS), LA_DRUM, N(LA_DRUM),
      "|.0300 .0360 .0051 .0261"
      "|00000 10060 20050 30060 00001 10061 20051 30261"
      "|41102 51162 61152 71162 41102 51162 61152 31262"
      "|90300 90360 90350 90260"
      "|00001 10061 20051 30061 00001 10061 20051 30261"
      "|41102 51162 61152 71162 41102 51162 61152 71162"
      "|81403" },
    { "Vértigo", 160, 66, SC_PHRYGIAN, 0xB26BFF,
      VE_LEAD, N(VE_LEAD), VE_BASS, N(VE_BASS), VE_DRUM, N(VE_DRUM),
      "|.0300 .0310 .0001 .0261"
      "|00000 10010 20000 30060 00001 10011 20001 30261"
      "|41102 51112 61102 71162 41102 51112 61102 71262"
      "|a0051 b0061 a0051 91261"
      "|00001 10011 20001 30061 00001 10011 20001 30261"
      "|41102 51112 61102 71162 41102 51112 61102 71162"
      "|81403" },
};
