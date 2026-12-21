#!/usr/bin/env python3
"""
Builds preguntas.pak from the question files, one per language.

    python3 apps/preguntas/tools/mk_pack.py [--check]

Reads apps/preguntas/questions/<code>.txt (es first, then the rest in name
order) and writes apps/preguntas/assets/preguntas.pak, which goes to the
card next to the .so (tools/install_apps.sh and the Store carry it).

Every line of a questions file is one question:

    cat|question|right answer|wrong|wrong|wrong

cat is geo, sci, his, dep, art, nat or tec. The checks, which stop the build:
six fields; a known category; only characters the watch's font has (ASCII
and Latin-1, plus the bullet and the euro sign); the question at most 110
characters and each answer at most 26; four different answers; no question
twice in a file. The files are written as translations of es.txt, line for
line: a file of another length, or a line of another category, is reported
(not an error: a language may have questions of its own).
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
QDIR = os.path.join(APP, "questions")
OUT = os.path.join(APP, "assets", "preguntas.pak")
CATS = ("geo", "sci", "his", "dep", "art", "nat", "tec")
MAX_Q, MAX_A = 110, 26


def font_has(ch):
    o = ord(ch)
    return 0x20 <= o <= 0x7E or 0xA0 <= o <= 0xFF or o in (0x2022, 0x20AC)


def check(code, lines):
    errs, seen = [], set()
    for n, line in enumerate(lines, 1):
        f = line.split("|")
        where = "%s.txt:%d" % (code, n)
        if len(f) != 6:
            errs.append("%s: %d fields" % (where, len(f)))
            continue
        if f[0] not in CATS:
            errs.append("%s: category %r" % (where, f[0]))
        bad = sorted({c for c in line if not font_has(c)})
        if bad:
            errs.append("%s: not in the font: %s" % (where, " ".join("U+%04X" % ord(c) for c in bad)))
        if not f[1] or len(f[1]) > MAX_Q:
            errs.append("%s: question of %d characters" % (where, len(f[1])))
        for a in f[2:]:
            if not a.strip() or len(a) > MAX_A:
                errs.append("%s: answer %r" % (where, a))
        if len({a.strip().lower() for a in f[2:]}) != 4:
            errs.append("%s: answers repeat" % where)
        if f[1] in seen:
            errs.append("%s: question repeated" % where)
        seen.add(f[1])
    return errs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="check only, write nothing")
    a = ap.parse_args()

    codes = sorted(p[:-4] for p in os.listdir(QDIR) if p.endswith(".txt") and len(p) == 6)
    if "es" in codes:
        codes.remove("es")
        codes.insert(0, "es")
    files, errs = {}, []
    for c in codes:
        with open(os.path.join(QDIR, c + ".txt"), encoding="utf-8") as fh:
            lines = [l for l in fh.read().split("\n") if l.strip()]
        errs += check(c, lines)
        files[c] = lines
    ref = files.get("es", [])
    for c in codes[1:]:
        if len(files[c]) != len(ref):
            print("note: %s has %d questions, es %d" % (c, len(files[c]), len(ref)))
        for n, (x, y) in enumerate(zip(ref, files[c]), 1):
            if x.split("|")[0] != y.split("|")[0]:
                print("note: %s.txt:%d is %s, es.txt:%d is %s" % (c, n, y.split("|")[0], n, x.split("|")[0]))
    for c in codes:
        per = {k: sum(1 for l in files[c] if l.startswith(k + "|")) for k in CATS}
        print("%s: %d questions  %s" % (c, len(files[c]), " ".join("%s %d" % kv for kv in per.items())))
    if errs:
        print("\n".join(errs))
        print("%d errors" % len(errs))
        sys.exit(1)
    if a.check:
        return

    head = b"PRG1" + struct.pack("<B3x", len(codes))
    table, body = b"", b""
    base = len(head) + 12 * len(codes)
    for c in codes:
        data = ("\n".join(files[c]) + "\n").encode("utf-8")
        table += c.encode("ascii") + struct.pack("<HII", len(files[c]), base + len(body), len(data))
        body += data
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as fh:
        fh.write(head + table + body)
    print("%s: %d languages, %d bytes" % (os.path.relpath(OUT), len(codes), len(head + table + body)))


if __name__ == "__main__":
    main()
