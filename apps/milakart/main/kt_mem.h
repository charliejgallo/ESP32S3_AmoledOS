/*
 * MILA KART - memory: PSRAM for everything, internal RAM only when asked for
 * by name and only while a margin stays free for the rest of the watch
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* PSRAM, always: a plain malloc under 1 KB would come out of internal RAM */
void  *kt_malloc(size_t n);
void  *kt_calloc(size_t n);
void   kt_free(void *p);
/* internal RAM while enough is left after it, PSRAM if not: what the bands
 * are drawn in. *fast (may be NULL) says which it was */
void  *kt_malloc_fast(size_t n, bool *fast);
/* internal RAM or nothing, never cleared by itself: the counters two cores
 * take from (the atomic instruction does not work on PSRAM) and what the DMA
 * reads */
void  *kt_malloc_int(size_t n, bool dma);

/* Making a world takes seconds. Its loops take their work from this counter,
 * in internal RAM, and one is made at a time; between two pieces they call
 * kt_rest(), which is the app's: it lets the board's idle task run and says
 * false when the app is closing. */
extern int *kt_next;
static inline int kt_take(void) { return __atomic_fetch_add(kt_next, 1, __ATOMIC_RELAXED); }
bool kt_rest(void);
