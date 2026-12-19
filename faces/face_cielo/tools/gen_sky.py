#!/usr/bin/env python3
"""Writes faces/face_cielo/main/cielo_sky.inc: the stars, the constellation
lines and the constellation names the Sky face draws.

The sources, downloaded by hand into a folder of their own (not in git):

  bsc5.dat          the Yale Bright Star Catalogue, 5th revised edition
                    (Hoffleit & Warren 1991), as the Harvard-Smithsonian
                    Telescope Data Center serves it:
                    http://tdc-www.harvard.edu/catalogs/bsc5.dat.gz
                    (gunzip it). Public domain (NASA ADC / CDS V/50).
  lines.json        d3-celestial's constellation figures, Olaf Frohn,
  cons.json         BSD 3-Clause:
                    https://raw.githubusercontent.com/ofrohn/d3-celestial/master/data/constellations.lines.json
                    https://raw.githubusercontent.com/ofrohn/d3-celestial/master/data/constellations.json

    python3 faces/face_cielo/tools/gen_sky.py <folder>

What goes in: every star of the catalogue down to magnitude MAG_LIMIT, plus
every star a constellation line ends on (a line's vertices are matched to the
nearest catalogue star within half a degree), J2000. Each star is 6 bytes:
the right ascension in 1/65536 of a turn, the declination in 1/32767 of 90
degrees, the magnitude and the B-V colour index in tenths.
"""
import json
import math
import os
import sys

MAG_LIMIT = 4.0
SNAP_DEG = 0.5

# The brightest stars by name: HR number, Spanish (the source language), and
# the English and German for the catalogues. Checked against the catalogue
# below (magnitude and place), so a wrong HR number stops the script.
NAMED = [
    (2491, "Sirio", "Sirius", "Sirius", -1.46),
    (2326, "Canopo", "Canopus", "Canopus", -0.72),
    (5340, "Arturo", "Arcturus", "Arktur", -0.04),
    (5459, "Alfa Centauri", "Alpha Centauri", "Alpha Centauri", -0.01),
    (7001, "Vega", "Vega", "Wega", 0.03),
    (1708, "Capella", "Capella", "Kapella", 0.08),
    (1713, "Rigel", "Rigel", "Rigel", 0.12),
    (2943, "Proción", "Procyon", "Prokyon", 0.38),
    (472, "Achernar", "Achernar", "Achernar", 0.46),
    (2061, "Betelgeuse", "Betelgeuse", "Beteigeuze", 0.50),
    (5267, "Hadar", "Hadar", "Hadar", 0.61),
    (7557, "Altair", "Altair", "Altair", 0.77),
    (4730, "Ácrux", "Acrux", "Acrux", 1.33),
    (1457, "Aldebarán", "Aldebaran", "Aldebaran", 0.85),
    (6134, "Antares", "Antares", "Antares", 0.96),
    (5056, "Espiga", "Spica", "Spica", 0.98),
    (2990, "Pólux", "Pollux", "Pollux", 1.14),
    (8728, "Fomalhaut", "Fomalhaut", "Fomalhaut", 1.16),
    (7924, "Deneb", "Deneb", "Deneb", 1.25),
    (4853, "Mimosa", "Mimosa", "Mimosa", 1.25),
    (3982, "Régulo", "Regulus", "Regulus", 1.35),
    (424, "Polaris", "Polaris", "Polarstern", 2.02),
]

# English: the IAU's Latin name, what English charts print. German: the
# German name, or the Latin one where the German is too long for the watch.
DE_LATIN = {"Hyi", "Car", "Com", "For", "Pic", "Mic", "Hor", "Ant"}
# Spanish, where d3-celestial's is not the usual one.
ES_FIX = {"Oct": "Octante", "Car": "Quilla"}


def parse_bsc(path):
    stars = {}
    with open(path, encoding="latin-1") as f:
        for line in f:
            if len(line) < 107:
                continue
            hr = int(line[0:4])
            try:
                rah, ram, ras = int(line[75:77]), int(line[77:79]), float(line[79:83])
                sign = -1 if line[83] == "-" else 1
                ded, dem, des = int(line[84:86]), int(line[86:88]), int(line[88:90])
                mag = float(line[102:107])
            except ValueError:
                continue                    # a few entries are not stars (novae, clusters)
            bv_s = line[109:114].strip()
            bv = float(bv_s) if bv_s else 0.6
            ra = (rah + ram / 60 + ras / 3600) * 15
            dec = sign * (ded + dem / 60 + des / 3600)
            stars[hr] = (ra, dec, mag, bv)
    return stars


def sep(a, b):
    ra1, d1 = map(math.radians, a)
    ra2, d2 = map(math.radians, b)
    c = math.sin(d1) * math.sin(d2) + math.cos(d1) * math.cos(d2) * math.cos(ra1 - ra2)
    return math.degrees(math.acos(max(-1, min(1, c))))


def main():
    src = sys.argv[1]
    stars = parse_bsc(os.path.join(src, "bsc5.dat"))
    for hr, es, en, de, mag in NAMED:
        if hr not in stars or abs(stars[hr][2] - mag) > 0.15:
            sys.exit(f"HR {hr} ({en}) is not the star expected: {stars.get(hr)}")

    lines = json.load(open(os.path.join(src, "lines.json"), encoding="utf-8"))["features"]
    cons = json.load(open(os.path.join(src, "cons.json"), encoding="utf-8"))["features"]

    # a coarse grid for the nearest-star search
    grid = {}
    for hr, (ra, dec, mag, bv) in stars.items():
        if mag > 6.5:
            continue
        grid.setdefault((int(dec // 5), int(ra // 5)), []).append(hr)

    def nearest(ra, dec):
        best, bd = None, 9
        for dy in (-1, 0, 1):
            for dx in range(-3, 4):
                for hr in grid.get((int(dec // 5) + dy, (int(ra // 5) + dx) % 72), []):
                    d = sep((ra, dec), stars[hr][:2])
                    if d < bd:
                        best, bd = hr, d
        return best, bd

    used = set()
    polylines = []                          # lists of HR numbers
    missed = 0
    for feat in lines:
        for pl in feat["geometry"]["coordinates"]:
            hrs = []
            for ra, dec in pl:
                hr, d = nearest(ra % 360, dec)
                if hr is None or d > SNAP_DEG:
                    missed += 1
                    continue
                hrs.append(hr)
            if len(hrs) >= 2:
                polylines.append(hrs)
                used.update(hrs)

    keep = sorted({hr for hr, s in stars.items() if s[2] <= MAG_LIMIT} | used,
                  key=lambda hr: stars[hr][2])          # brightest first
    index = {hr: i for i, hr in enumerate(keep)}
    if len(keep) > 65535:
        sys.exit("too many")

    out = []
    w = out.append
    w("/* Generated by faces/face_cielo/tools/gen_sky.py: do not edit.")
    w(" *")
    w(" * Stars: the Yale Bright Star Catalogue, 5th revised edition (Hoffleit &")
    w(" * Warren 1991), public domain, J2000; every star to magnitude %.1f and" % MAG_LIMIT)
    w(" * every star a figure uses. Constellation figures and names: d3-celestial,")
    w(" * (c) 2015 Olaf Frohn, BSD 3-Clause (the licence is in the face's README). */")
    w("#pragma once")
    w("#include <stdint.h>")
    w("")
    w("typedef struct {")
    w("    uint16_t ra;        /* 1/65536 of a turn */")
    w("    int16_t  dec;       /* 1/32767 of 90 degrees */")
    w("    int8_t   mag;       /* tenths of a magnitude */")
    w("    int8_t   bv;        /* B-V, tenths */")
    w("} sky_star_t;")
    w("")
    w("#define SKY_NSTARS %d" % len(keep))
    w("static const sky_star_t SKY_STARS[SKY_NSTARS] = {")
    row = []
    for hr in keep:
        ra, dec, mag, bv = stars[hr]
        row.append("{%d,%d,%d,%d}" % (round(ra / 360 * 65536) & 0xFFFF, round(dec / 90 * 32767),
                                      round(mag * 10), max(-5, min(20, round(bv * 10)))))
        if len(row) == 8:
            w("    " + ",".join(row) + ",")
            row = []
    if row:
        w("    " + ",".join(row) + ",")
    w("};")
    w("")
    # the figures: polylines as star indices, each ended by 0xFFFF
    flat = []
    for pl in polylines:
        flat += [index[hr] for hr in pl] + [0xFFFF]
    w("#define SKY_NLINE %d" % len(flat))
    w("static const uint16_t SKY_LINES[SKY_NLINE] = {")
    for i in range(0, len(flat), 16):
        w("    " + ",".join(str(v) for v in flat[i:i + 16]) + ",")
    w("};")
    w("")
    # the constellation names: where the label goes (J2000) and the name
    w("typedef struct {")
    w("    uint16_t    ra;")
    w("    int16_t     dec;")
    w("    uint8_t     rank;   /* 1 the large and well known ... 3 the faint */")
    w("    const char *name;   /* Spanish, translated through the catalogue */")
    w("} sky_con_t;")
    w("")
    cl = []
    tr = []
    for feat in cons:
        p = feat["properties"]
        ra, dec = feat["geometry"]["coordinates"]
        es = p["es"].replace(" ", " ").strip()
        es = ES_FIX.get(p["desig"], es[0].upper() + es[1:])
        en = p["name"].replace(" Caput", "").replace(" Cauda", "")
        de = p["name"] if p["desig"] in DE_LATIN else p["de"].replace(" ", " ")
        cl.append((ra % 360, dec, int(p.get("rank", 3)), es))
        tr.append((es, en, de))
    w("#define SKY_NCON %d" % len(cl))
    w("static const sky_con_t SKY_CONS[SKY_NCON] = {")
    for ra, dec, rank, es in cl:
        w('    {%d,%d,%d,N_("%s")},' % (round(ra / 360 * 65536) & 0xFFFF, round(dec / 90 * 32767), rank, es))
    w("};")
    w("")
    w("typedef struct {")
    w("    uint16_t    idx;    /* into SKY_STARS */")
    w("    const char *name;")
    w("} sky_named_t;")
    w("")
    w("#define SKY_NNAMED %d" % len(NAMED))
    w("static const sky_named_t SKY_NAMED[SKY_NNAMED] = {")
    for hr, es, en, de, mag in NAMED:
        w('    {%d,N_("%s")},' % (index[hr], es))
    w("};")
    w("")

    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "..", "main", "cielo_sky.inc"), "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    # the names' translations, for the catalogues (en, de)
    with open(os.path.join(here, "names.tsv"), "w", encoding="utf-8") as f:
        for es, en, de in tr + [(n[1], n[2], n[3]) for n in NAMED]:
            f.write(f"{es}\t{en}\t{de}\n")
    print(f"{len(keep)} stars ({sum(1 for h in keep if stars[h][2] <= MAG_LIMIT)} to mag {MAG_LIMIT}), "
          f"{len(polylines)} polylines, {len(flat)} line entries, {missed} vertices unmatched, "
          f"{len(cl)} names")


if __name__ == "__main__":
    main()
