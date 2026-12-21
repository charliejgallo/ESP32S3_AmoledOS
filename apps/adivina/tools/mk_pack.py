#!/usr/bin/env python3
"""
Builds adivina.pak from the word files, one per language.

    python3 apps/adivina/tools/mk_pack.py [--check]

Reads apps/adivina/words/<code>.txt (es first, then the rest in name order)
and writes apps/adivina/assets/adivina.pak, which goes to the card next to
the .so (tools/install_apps.sh and the Store carry it).

Every line of a words file is one word:

    cat|word

cat is ani, pro, obj, com, dep, per, acc or mix. '~' inside a word marks a
place where the watch may break it with a hyphen when it does not fit on one
line (German compounds: "Rettungs~schwimmer"). Lines that start with '#' and
empty lines are left out of the pack.

The checks, which stop the build: two fields; a known category; only
characters the watch's font has (ASCII and Latin-1, plus Œ/œ); a word of at
most 30 characters; no word twice in a file. The files are written as
adaptations of es.txt: a category with fewer than 50 words is reported.
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
WDIR = os.path.join(APP, "words")
OUT = os.path.join(APP, "assets", "adivina.pak")
CATS = ("ani", "pro", "obj", "com", "dep", "per", "acc", "mix")
MAX_W = 30
MIN_PER_CAT = 50


def font_has(ch):
    o = ord(ch)
    return 0x20 <= o <= 0x7E or 0xA0 <= o <= 0xFF or o in (0x152, 0x153)


def read(code):
    with open(os.path.join(WDIR, code + ".txt"), encoding="utf-8") as fh:
        out = []
        for n, line in enumerate(fh.read().split("\n"), 1):
            line = line.strip()
            if line and not line.startswith("#"):
                out.append((n, line))
        return out


def check(code, lines):
    errs, seen = [], {}
    for n, line in lines:
        f = line.split("|")
        where = "%s.txt:%d" % (code, n)
        if len(f) != 2:
            errs.append("%s: %d fields" % (where, len(f)))
            continue
        if f[0] not in CATS:
            errs.append("%s: category %r" % (where, f[0]))
        w = f[1].strip()
        bad = sorted({c for c in w if not font_has(c)})
        if bad:
            errs.append("%s: not in the font: %s" % (where, " ".join("U+%04X" % ord(c) for c in bad)))
        plain = w.replace("~", "")
        if not plain or len(plain) > MAX_W:
            errs.append("%s: word of %d characters" % (where, len(plain)))
        if "~~" in w or w.startswith("~") or w.endswith("~") or "~ " in w or " ~" in w:
            errs.append("%s: a '~' out of place" % where)
        key = plain.lower()
        if key in seen:
            errs.append("%s: %r already at line %d" % (where, plain, seen[key]))
        seen[key] = n
    return errs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="check only, write nothing")
    a = ap.parse_args()

    codes = sorted(p[:-4] for p in os.listdir(WDIR) if p.endswith(".txt") and len(p) == 6)
    if "es" in codes:
        codes.remove("es")
        codes.insert(0, "es")
    files, errs = {}, []
    for c in codes:
        lines = read(c)
        errs += check(c, lines)
        files[c] = [l for _, l in lines]
    for c in codes:
        per = {k: sum(1 for l in files[c] if l.startswith(k + "|")) for k in CATS}
        print("%s: %d words  %s" % (c, len(files[c]), " ".join("%s %d" % kv for kv in per.items())))
        for k, v in per.items():
            if v < MIN_PER_CAT:
                print("note: %s has only %d words in %s" % (c, v, k))
    if errs:
        print("\n".join(errs))
        print("%d errors" % len(errs))
        sys.exit(1)
    if a.check:
        return

    head = b"ADV1" + struct.pack("<B3x", len(codes))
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
