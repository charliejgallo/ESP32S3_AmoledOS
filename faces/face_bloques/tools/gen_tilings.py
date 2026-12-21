#!/usr/bin/env python3
"""Tiles the Bloques face's ten digits with pieces of four squares, offline.

Each digit is a 3x5 font whose every dot is 2x2 cells, so a digit is a
6x10 grid of cells and its cell count is a multiple of four. A randomised
exact-cover search tiles it with the seven pieces of four squares; a tiling
is kept only if the pieces can be dropped straight down into place one after
another, each through empty columns:

    piece A must land before piece B when, in a column both use, A has a cell
    below one of B's (B, landing first, would be in A's way).

Those constraints must have no cycle. The drop order is then built bottom-up:
of the pieces whose constraints are met, the lowest goes next.

The pieces that make a tiling are scored for variety (many kinds, few 2x2
squares, no two of a kind touching side by side), and the best VARIANTS
different tilings of each digit go to main/bloques_tilings.h, so a rebuild
(the tap) can show another way of making the same digit, and into the
preview of web/face_bloques.html.

    python3 faces/face_bloques/tools/gen_tilings.py

Deterministic: the same seed gives the same header.
"""
import os
import random

W, H = 6, 10
VARIANTS = 4
TRIES = 4000            # tilings sampled per digit
SEED = 20261220

# the font: 3 wide, 5 tall
FONT = {
    0: ["###", "#.#", "#.#", "#.#", "###"],
    1: [".#.", "##.", ".#.", ".#.", "###"],
    2: ["###", "..#", "###", "#..", "###"],
    3: ["###", "..#", "###", "..#", "###"],
    4: ["#.#", "#.#", "###", "..#", "..#"],
    5: ["###", "#..", "###", "..#", "###"],
    6: ["###", "#..", "###", "#.#", "###"],
    7: ["###", "..#", "..#", "..#", "..#"],
    8: ["###", "#.#", "###", "#.#", "###"],
    9: ["###", "#.#", "###", "..#", "###"],
}

# the seven pieces, by kind; the face gives each kind its own colour
BASE = {
    0: [(0, 0), (1, 0), (2, 0), (3, 0)],          # the bar
    1: [(0, 0), (1, 0), (0, 1), (1, 1)],          # the square
    2: [(0, 0), (1, 0), (2, 0), (1, 1)],          # the tee
    3: [(1, 0), (2, 0), (0, 1), (1, 1)],          # the step right
    4: [(0, 0), (1, 0), (1, 1), (2, 1)],          # the step left
    5: [(0, 0), (0, 1), (1, 1), (2, 1)],          # the hook left
    6: [(2, 0), (0, 1), (1, 1), (2, 1)],          # the hook right
}


def norm(cells):
    mx = min(x for x, _ in cells)
    my = min(y for _, y in cells)
    return tuple(sorted((x - mx, y - my) for x, y in cells))


def orientations(cells):
    out = set()
    c = cells
    for _ in range(4):
        c = [(-y, x) for x, y in c]
        out.add(norm(c))
    return sorted(out)


SHAPES = [(k, o) for k in BASE for o in orientations(BASE[k])]


def digit_cells(d):
    cells = set()
    for my, row in enumerate(FONT[d]):
        for mx, ch in enumerate(row):
            if ch == "#":
                for dy in range(2):
                    for dx in range(2):
                        cells.add((2 * mx + dx, 2 * my + dy))
    return cells


def tile(cells, rng):
    """One random tiling: a list of (kind, cells), or None."""
    free = set(cells)
    out = []

    def first():
        return min(free, key=lambda p: (p[1], p[0]))

    def go():
        if not free:
            return True
        fx, fy = first()
        opts = SHAPES[:]
        rng.shuffle(opts)
        for kind, shape in opts:
            # anchor: the shape's first cell in reading order goes on (fx, fy)
            ax, ay = min(shape, key=lambda p: (p[1], p[0]))
            placed = [(fx + x - ax, fy + y - ay) for x, y in shape]
            if all(p in free for p in placed):
                for p in placed:
                    free.discard(p)
                out.append((kind, placed))
                if go():
                    return True
                out.pop()
                for p in placed:
                    free.add(p)
        return False

    return out if go() else None


def drop_order(pieces, rng):
    """The pieces in an order they can be dropped in, or None."""
    n = len(pieces)
    before = [set() for _ in range(n)]          # before[b]: must land before b
    for a in range(n):
        for b in range(n):
            if a == b:
                continue
            for xa, ya in pieces[a][1]:
                if any(xb == xa and yb < ya for xb, yb in pieces[b][1]):
                    before[b].add(a)
                    break
    done, order = set(), []
    while len(order) < n:
        ready = [i for i in range(n) if i not in done and before[i] <= done]
        if not ready:
            return None                         # a cycle
        low = max(max(y for _, y in pieces[i][1]) for i in ready)
        cand = [i for i in ready if max(y for _, y in pieces[i][1]) == low]
        i = rng.choice(cand)
        done.add(i)
        order.append(i)
    return [pieces[i] for i in order]


def score(pieces):
    kinds = [k for k, _ in pieces]
    s = 3.0 * len(set(kinds)) - 2.0 * kinds.count(1)
    # two pieces of a kind side by side read as one blob of colour
    owner = {}
    for i, (_, cells) in enumerate(pieces):
        for c in cells:
            owner[c] = i
    same = 0
    for (x, y), i in owner.items():
        for nx, ny in ((x + 1, y), (x, y + 1)):
            j = owner.get((nx, ny))
            if j is not None and j != i and pieces[j][0] == pieces[i][0]:
                same += 1
    return s - 0.8 * same


def key(pieces):
    return tuple(sorted(tuple(sorted(c)) for _, c in pieces))


def main():
    rng = random.Random(SEED)
    table = {}
    for d in range(10):
        cells = digit_cells(d)
        assert len(cells) % 4 == 0
        found = {}
        for _ in range(TRIES):
            t = tile(cells, rng)
            if not t:
                continue
            k = key(t)
            if k in found:
                continue
            o = drop_order(t, rng)
            if o:
                found[k] = o
        best = sorted(found.values(), key=score, reverse=True)
        pick = best[:VARIANTS]
        assert len(pick) == VARIANTS, (d, len(found))
        table[d] = pick
        print("digit %d: %d cells, %d pieces, %d tilings, scores %s" % (
            d, len(cells), len(cells) // 4, len(found),
            " ".join("%.1f" % score(p) for p in pick)))

    most = max(len(v[0]) for v in table.values())
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, "..", "main", "bloques_tilings.h")
    with open(out, "w") as f:
        f.write("/* Generated by faces/face_bloques/tools/gen_tilings.py: do not edit. */\n")
        f.write("#pragma once\n\n#include <stdint.h>\n\n")
        f.write("#define BT_W        %d       /* a digit's cells across */\n" % W)
        f.write("#define BT_H        %d      /* and down */\n" % H)
        f.write("#define BT_VARIANTS %d       /* tilings of each digit */\n" % VARIANTS)
        f.write("#define BT_MAX      %d      /* the most pieces in a digit */\n\n" % most)
        f.write("/* A piece: its kind (0..6) and its four cells, each y * BT_W + x. */\n")
        f.write("typedef struct {\n    uint8_t kind;\n    uint8_t cell[4];\n} bt_piece_t;\n\n")
        f.write("/* How many pieces each digit takes. */\n")
        f.write("static const uint8_t BT_COUNT[10] = { %s };\n\n" % ", ".join(
            str(len(table[d][0])) for d in range(10)))
        f.write("/* [digit][variant][n]: in the order they drop, bottom up. */\n")
        f.write("static const bt_piece_t BT_PIECES[10][BT_VARIANTS][BT_MAX] = {\n")
        for d in range(10):
            f.write("    { /* %d */\n" % d)
            for v in table[d]:
                items = []
                for kind, cells in v:
                    cs = sorted(y * W + x for x, y in cells)
                    items.append("{%d,{%s}}" % (kind, ",".join(str(c) for c in cs)))
                f.write("        { %s },\n" % ", ".join(items))
            f.write("    },\n")
        f.write("};\n")
    print("wrote", os.path.normpath(out))

    # the same tilings for the preview of its page, between two markers
    page = os.path.join(here, "..", "web", "face_bloques.html")
    with open(page) as f:
        html = f.read()
    a = html.index("/* TILINGS:")
    a = html.index("\n", a) + 1
    b = html.index("/* /TILINGS */")
    rows = []
    for d in range(10):
        rows.append("  [" + ", ".join(
            "[" + ",".join("[%d,%s]" % (k, ",".join(str(c) for c in sorted(y * W + x for x, y in cells)))
                           for k, cells in v) + "]" for v in table[d]) + "]")
    html = html[:a] + "const TILINGS = [\n" + ",\n".join(rows) + "\n];\n" + html[b:]
    with open(page, "w") as f:
        f.write(html)
    print("wrote", os.path.normpath(page))


if __name__ == "__main__":
    main()
