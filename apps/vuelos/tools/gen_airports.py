#!/usr/bin/env python3
"""Vuelos: the airports pack, assets/vuelos.pak.

The airports come from OurAirports (https://ourairports.com/data/), whose
data are in the public domain. Either their airports.csv:

    python3 apps/vuelos/tools/gen_airports.py airports.csv -o apps/vuelos/assets/vuelos.pak

or P4OS's vuelos_p4.pak (format VLA1, made from that same CSV), which is how
the pack in git was made:

    python3 apps/vuelos/tools/gen_airports.py --from-p4 vuelos_p4.pak -o apps/vuelos/assets/vuelos.pak

What goes in: every large and medium airport and the small ones with a
four-letter ICAO-style code (the ones that show on charts); no heliports,
closed fields or seaplane bases. The format is in main/vl_air.c: 16 bytes an
airport, sorted by latitude, so the app finds its band with a binary search
on the card and reads only that.
"""
import argparse
import csv
import struct
import sys

KIND = {"large_airport": 0, "medium_airport": 1, "small_airport": 2}


def is_code(s):
    return len(s) == 4 and s.isalpha() and s.isupper()


def from_csv(path):
    out = []
    with open(path, newline="", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            t = r.get("type", "")
            if t not in KIND:
                continue
            code = (r.get("icao_code") or r.get("gps_code") or "").strip()
            if not is_code(code):
                code = r.get("ident", "").strip()
            if t == "small_airport" and not is_code(code):
                continue
            try:
                lat, lon = float(r["latitude_deg"]), float(r["longitude_deg"])
            except (KeyError, ValueError):
                continue
            iata = (r.get("iata_code") or "").strip()
            out.append((lat, lon, KIND[t], code[:4], iata[:3]))
    return out


def from_p4(path):
    data = open(path, "rb").read()
    if data[:4] != b"VLA1":
        sys.exit("not a VLA1 pack")
    n = struct.unpack_from("<I", data, 4)[0]
    out = []
    for i in range(n):
        o = 8 + 48 * i
        lat, lon, k = struct.unpack_from("<iiB", data, o)
        if k > 2:
            continue                    # heliports stay out
        icao = data[o + 9:o + 13].rstrip(b"\0").decode("ascii", "replace")
        iata = data[o + 13:o + 16].rstrip(b"\0").decode("ascii", "replace")
        out.append((lat / 1e5, lon / 1e5, k, icao, iata))
    return out


def write(rows, path):
    rows.sort(key=lambda a: a[0])
    with open(path, "wb") as f:
        f.write(b"VLW1" + struct.pack("<I", len(rows)))
        for lat, lon, k, icao, iata in rows:
            f.write(struct.pack("<iiB", round(lat * 1e5), round(lon * 1e5), k))
            f.write(icao.encode("ascii", "replace")[:4].ljust(4, b"\0"))
            f.write(iata.encode("ascii", "replace")[:3].ljust(3, b"\0"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src", help="OurAirports' airports.csv, or with --from-p4 P4OS's vuelos_p4.pak")
    ap.add_argument("--from-p4", action="store_true")
    ap.add_argument("-o", "--out", default="vuelos.pak")
    a = ap.parse_args()
    rows = from_p4(a.src) if a.from_p4 else from_csv(a.src)
    if not rows:
        sys.exit("no airports read")
    write(rows, a.out)
    kinds = [sum(1 for r in rows if r[2] == k) for k in range(3)]
    print(f"{a.out}: {len(rows)} airports (large {kinds[0]}, medium {kinds[1]}, small {kinds[2]}), "
          f"{(8 + 16 * len(rows)) / 1024:.0f} KB")


if __name__ == "__main__":
    main()
