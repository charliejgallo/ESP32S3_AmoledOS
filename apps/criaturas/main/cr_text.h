/*
 * Criaturas - names and numbers as the screen shows them.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* "Grifo" */
const char *cr_species_name(int s);
/* "Grifo" for a pure one, "Grifo de brasa" for a rare one */
void cr_beast_name(int body, int elem, char *out, size_t n);
/* "de brasa": the element alone, for a second line */
void cr_elem_name(int body, int elem, char *out, size_t n);
/* 950, 12,3 k, 4,5 M, 1,2 B... (the decimal mark is the language's) */
void cr_fmt_num(uint64_t v, char *out, size_t n);
/* 45 s, 3 min, 1 h 20 min */
void cr_fmt_dur(int32_t s, char *out, size_t n);
/* 3:05 or 1:02:05, for a countdown */
void cr_fmt_clock(int32_t s, char *out, size_t n);
