/*
 * CAUCE - the levels (see cc_levels.h).
 *
 * Made by tools/cc_harness.c gen: a random way from the entry to the exit,
 * the other cells filled, the hole walked about to scramble it, and kept
 * when the breadth-first search's least was the one wanted. "verify" checks
 * every map, every least and every solution.
 *
 *   1-4    4x4, wood only, least 2 to 5
 *   5-8    a stone (5, 8) and a metal piece (7), least 6 to 9
 *   9-16   crossings (9, 11, 13, 15), least 10 to 20
 *   17-24  5x5, least 12 to 26
 */
#include "cc_levels.h"

static const cc_level_t LEVELS[] = {
    { "F<##/|#F#/|#-s/L-J.",  2, "RD" },
    { "###v/#s||/#|#J/#L-.",  3, "DDR" },
    { "####/e-7#/LF-J/.<-F",  4, "DLLL" },
    { ".7-#/v#7#/JFL7/Le-J",  5, "LUURU" },
    { "##7s/7-.|/-#F|/@^LJ",  6, "DRUULD" },
    { "#v##/##|#/#J|#/.n##",  7, "DLLDRUL" },
    { "e--3/#F<./#-J|/L###",  8, "URRURDLU" },
    { ".@F7/-F|^/n|7|/#LJL",  9, "ULLURDLUL" },
    { "-L7./F7-^/e-+-/-#J|", 10, "RURDRULULU" },
    { "L-7|/F|wJ/v#JF/Lh.@", 11, "DLDDRRRULDR" },
    { ".v7J/J|+F/L|Ls/#F#J", 12, "ULURDLUULDDD" },
    { "LvJ|/|1JF/L@F7/e.-J", 14, "LDDLDRULUURDDL" },
    { "7LF</+L|3/Fw.J/|L7#", 15, "DRRUULLDDRDRUUU" },
    { "F.@s/7|L|/JF|J/^@-|", 16, "UULDRRULDRDLUULU" },
    { ">F.F/@77J/LJ|i/+FJn", 18, "LURDRUULDRURULLDDD" },
    { "vJL-/L.J7/F|i|/e-7|", 20, "URDLLLUURRDDLLUURRDD" },
    { ".<-7-/FL-7@/7F-JL/s#-J#/L|-|7", 12, "ULLUULURDRUL" },
    { "F-7.#/isJJ|/|#L--/LF-77/|L<#L", 14, "UUURRRULDRDLUR" },
    { "##F|-/-#L77/F+@|n/.#F+L/#+^J7", 16, "DDLLDLUUULURDDDR" },
    { "JF--7/@|@7^/-Lh#7/##F|J/.n#7L", 18, "DLLULLDDRURULLDRDD" },
    { "F7F-w/|Lx-|/|@-##/L-7^./L|J#F", 20, "DRRURRULLDRULLLDDRRU" },
    { "F<@-+/LF-#7/7|-#-/sJ@7|/.L7J-", 22, "LDDDLLULDRRULUULDDDRUU" },
    { "|.|Lw/F7|JF/+@|-|/-|@-7/1||J^", 24, "LLULUURDRDDLUULDRUULDDRR" },
    { ".eJ73/|#F|^/|F@#L/7+-+|/L7@J7", 26, "UUUULDDRULDRDLUULLDDRDLURR" },
};

int cc_level_count(void)
{
    return (int)(sizeof LEVELS / sizeof LEVELS[0]);
}

const cc_level_t *cc_level_get(int i)
{
    if (i < 0) i = 0;
    if (i >= cc_level_count()) i = cc_level_count() - 1;
    return &LEVELS[i];
}
