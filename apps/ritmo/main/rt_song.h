/*
 * RITMO - the songs, their sound and their note maps
 *
 * A song is written like a tracker module: one-bar patterns of sixteen
 * steps for the lead, the bass and the drums, and an arrangement that says,
 * bar by bar, which pattern of each plays over which chord. rt_song_build()
 * turns that into events with sample positions (the sound) and, for each
 * difficulty, a list of notes with times in milliseconds (the game). Both
 * come from the same steps, so a note is always on its sound.
 *
 * The synthesis keeps no state between samples: every sample is the sum of
 * the events that cover it, each computed from its own start. Playback can
 * then start or jump anywhere (a restart, the rewind after a pause) and
 * sound exactly the same.
 *
 * No LVGL here: tools/rt_harness.c compiles this file with plain cc.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RT_RATE        16000           /* samples a second, mono 16-bit */
#define RT_SONGS       5
#define RT_LANES       4
#define RT_TAIL_MS     1500            /* after the last bar: the releases, then the results */

enum { RT_EASY, RT_NORMAL, RT_HARD, RT_DIFFS };
enum { RT_CH_LEAD, RT_CH_BASS, RT_CH_ARP, RT_CH_DRUM, RT_CH_N };

/* drum sounds, one-shot tables built once */
enum { DR_KICK, DR_SNARE, DR_HAT, DR_OPEN, DR_CRASH, DR_CLICK, DR_CLICK_HI, DR_N };

/* the arp channel's two voices */
enum { ARP_PLUCK, ARP_PAD };

typedef struct {
    const char        *name;        /* a proper noun: not translated */
    uint8_t            bpm;
    uint8_t            root;        /* MIDI note of the lead's degree 0 */
    uint8_t            scale;       /* RT_SCALE_* */
    uint32_t           color;       /* the neon of its row */
    const char *const *lead;
    uint8_t            nlead;
    const char *const *bass;
    uint8_t            nbass;
    const char *const *drum;
    uint8_t            ndrum;
    const char        *arr;         /* bars "LBDcA", '|' starts a section */
} rt_song_def_t;

typedef struct {
    uint32_t start;                 /* sample */
    uint32_t len;                   /* gate, samples */
    uint32_t inc;                   /* phase step, a turn is 2^32 (tones) */
    uint8_t  kind;                  /* the drum, or the arp's voice */
    uint8_t  vel;                   /* 0..255 */
} rt_ev_t;

enum { RT_NF_HOLD = 1, RT_NF_DOUBLE = 2 };

typedef struct {
    int32_t t;                      /* ms of song time: when it is heard */
    int32_t end;                    /* hold: when to let go; tap: = t */
    uint8_t lane;
    uint8_t flags;
    int16_t pair;                   /* the other half of a double, or -1 */
} rt_note_t;

typedef struct {
    const rt_song_def_t *def;
    int       index;
    int       bars;
    uint32_t  samples;              /* music + tail */
    int32_t   ms;                   /* the same, in ms */
    rt_ev_t  *ev[RT_CH_N];
    int       nev[RT_CH_N];
    int       cur[RT_CH_N];         /* render cursors */
    int32_t   lp;                   /* the master low-pass, the only state */
    rt_note_t *notes[RT_DIFFS];
    int       nnotes[RT_DIFFS];
    int       nholds[RT_DIFFS];
    int       ndoubles[RT_DIFFS];
    int32_t   beat_ms_x1000;        /* one beat, in microseconds */
} rt_song_t;

extern const rt_song_def_t RT_SONG_DEFS[RT_SONGS];

/* PSRAM on the board (rt_synth.c) */
void *rt_alloc(size_t n);
void  rt_free(void *p);

/* Once per app: the drum tables and the sine (PSRAM). */
bool rt_synth_init(void);
void rt_synth_free(void);

/* The song's events and its three maps. 'doubles' false: a board without a
 * second finger gets none. */
bool rt_song_build(rt_song_t *s, int index, bool doubles);
/* The calibration's click track: four high clicks, then 'beats' at 'bpm'. */
bool rt_song_build_clicks(rt_song_t *s, int bpm, int beats);
void rt_song_free(rt_song_t *s);

/* sample 'pos' of the song onwards (negative: silence before it) */
void rt_song_render(rt_song_t *s, int32_t pos, int16_t *out, int n);
/* after a jump: the cursors are found again */
void rt_song_seek(rt_song_t *s, int32_t pos);

/* sample of a step (sixteenth) of the song */
uint32_t rt_step_sample(const rt_song_def_t *d, uint32_t step);
int32_t  rt_step_ms(const rt_song_def_t *d, uint32_t step);

/* to see in the menu how hard a map is: notes a second over its busiest
 * eight seconds, times ten */
int rt_song_peak_density(const rt_song_t *s, int diff);
