#!/usr/bin/env python3
"""
World's map for the Mundo face: writes faces/face_mundo/main/mundo_map.h.

Every source is Natural Earth (naturalearthdata.com), which is in the public
domain:

  ne_50m_land          the land                      (1:50m physical)
  ne_50m_lakes         the big lakes, taken out       (1:50m physical)
  NE1_50M_SR_W         the colour of the land         (1:50m raster, Natural Earth I
                                                        with shaded relief and water)
  ne_10m_urban_areas   where the lights are at night  (1:10m cultural)
  ne_10m_populated_places_simple
                       how bright they are            (1:10m cultural)

    python3 faces/face_mundo/tools/gen_map.py <dir with all of them unzipped>

The map is equirectangular, 368 x 184 (the screen's width, 0.978 degree a
pixel), from 180 W and 90 N. Three layers, each one byte a pixel, run-length
coded (PackBits: a control byte under 128 copies the next n+1 bytes, from 128
up repeats the next byte n-125 times):

  land    how much of the pixel is land, 0..15
  tint    the land's colour, an index into MAP_PAL (0 where there is no land)
  lights  the city lights, 0..15

The face decodes them once, when it is mounted.
"""
import math
import os
import struct
import sys

try:
    from PIL import Image, ImageDraw, ImageFilter
except ImportError:                 # run with -I: the user's site is not on the path
    import site
    sys.path.append(site.getusersitepackages())
    from PIL import Image, ImageDraw, ImageFilter

Image.MAX_IMAGE_PIXELS = None

W, H = 368, 184
SS = 8                              # supersampling for the polygons
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "main", "mundo_map.h")
NPAL = 48                           # land colours


# ------------------------------------------------------------------ shapefiles --

def shp_records(path):
    """(shape type, parts) for every record: parts are lists of (lon, lat)."""
    with open(path, "rb") as f:
        data = f.read()
    i = 100
    while i + 8 <= len(data):
        _, words = struct.unpack(">ii", data[i:i + 8])
        rec = data[i + 8:i + 8 + words * 2]
        i += 8 + words * 2
        st = struct.unpack("<i", rec[:4])[0]
        if st == 0:
            yield st, []
        elif st == 1:
            x, y = struct.unpack("<dd", rec[4:20])
            yield st, [[(x, y)]]
        elif st in (5, 15, 25):
            nparts, npts = struct.unpack("<ii", rec[36:44])
            parts = list(struct.unpack("<%di" % nparts, rec[44:44 + 4 * nparts]))
            off = 44 + 4 * nparts
            pts = [struct.unpack("<dd", rec[off + 16 * k:off + 16 * k + 16]) for k in range(npts)]
            parts.append(npts)
            yield st, [pts[parts[k]:parts[k + 1]] for k in range(nparts)]
        else:
            raise SystemExit("shape type %d not handled" % st)


def dbf_records(path):
    with open(path, "rb") as f:
        data = f.read()
    n, hlen, rlen = struct.unpack("<IHH", data[4:12])
    fields = []
    o = 32
    while data[o] != 0x0D:
        name = data[o:o + 11].split(b"\0")[0].decode("latin-1")
        ftype = chr(data[o + 11])
        flen = data[o + 16]
        fields.append((name, ftype, flen))
        o += 32
    for r in range(n):
        rec = data[hlen + r * rlen:hlen + (r + 1) * rlen]
        p = 1
        row = {}
        for name, ftype, flen in fields:
            v = rec[p:p + flen].decode("utf-8", "replace").strip()
            p += flen
            row[name] = v
        yield row


def ring_area(pts):
    a = 0.0
    for k in range(len(pts)):
        x0, y0 = pts[k]
        x1, y1 = pts[(k + 1) % len(pts)]
        a += x0 * y1 - x1 * y0
    return a / 2


def to_px(lon, lat):
    return ((lon + 180.0) / 360.0 * W * SS, (90.0 - lat) / 180.0 * H * SS)


def raster(shp, keep=lambda i: True):
    """Coverage of the polygons, W*SS x H*SS, outer rings filled, holes cut."""
    im = Image.new("L", (W * SS, H * SS), 0)
    d = ImageDraw.Draw(im)
    for idx, (st, parts) in enumerate(shp_records(shp)):
        if not keep(idx):
            continue
        # shapefile outer rings go clockwise (negative area with y up)
        outer = [p for p in parts if ring_area(p) <= 0]
        holes = [p for p in parts if ring_area(p) > 0]
        for p in outer:
            d.polygon([to_px(*q) for q in p], fill=255)
        for p in holes:
            d.polygon([to_px(*q) for q in p], fill=0)
    return im


# --------------------------------------------------------------------- layers --

def land_layer(src):
    land = raster(os.path.join(src, "ne_50m_land.shp"))
    lakes_dbf = list(dbf_records(os.path.join(src, "ne_50m_lakes.dbf")))
    # only the lakes the map can show: the Great Lakes, Victoria, Baikal...
    lakes = raster(os.path.join(src, "ne_50m_lakes.shp"),
                   keep=lambda i: int(float(lakes_dbf[i].get("scalerank") or 9)) <= 1)
    land = Image.composite(Image.new("L", land.size, 0), land, lakes)
    return land


def tint_layer(src, land_big):
    tif = os.path.join(src, "NE1_50M_SR_W", "NE1_50M_SR_W.tif")
    if not os.path.exists(tif):
        tif = os.path.join(src, "NE1_50M_SR_W.tif")
    ne = Image.open(tif).convert("RGB")
    # the land's colour, averaged over the land only: weight by the mask
    big_w, big_h = W * 4, H * 4
    ne = ne.resize((big_w, big_h), Image.BOX)
    mask = land_big.resize((big_w, big_h), Image.BOX)
    px, m = ne.load(), mask.load()
    out = []
    for y in range(H):
        for x in range(W):
            r = g = b = wsum = 0
            for j in range(4):
                for i in range(4):
                    w = m[4 * x + i, 4 * y + j]
                    if w:
                        c = px[4 * x + i, 4 * y + j]
                        r += c[0] * w
                        g += c[1] * w
                        b += c[2] * w
                        wsum += w
            out.append(None if wsum == 0 else (r / wsum, g / wsum, b / wsum))
    # a coastal pixel that saw no land at 4x still gets the nearest colour
    filled = [c for c in out if c]
    img = Image.new("RGB", (len(filled), 1))
    img.putdata([tuple(int(v) for v in c) for c in filled])
    q = img.quantize(colors=NPAL, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[:NPAL * 3]
    qd = list(q.getdata())
    idx = []
    k = 0
    for c in out:
        if c:
            idx.append(qd[k] + 1)
            k += 1
        else:
            idx.append(0)
    colours = [(pal[3 * i], pal[3 * i + 1], pal[3 * i + 2]) for i in range(NPAL)]
    return idx, colours


def lights_layer(src):
    urban = raster(os.path.join(src, "ne_10m_urban_areas.shp")).resize((W, H), Image.BOX)
    acc = [[0.0] * W for _ in range(H)]
    u = urban.load()
    for y in range(H):
        for x in range(W):
            acc[y][x] += u[x, y] / 255.0 * 1.6
    rows = list(dbf_records(os.path.join(src, "ne_10m_populated_places_simple.dbf")))
    for row, (st, parts) in zip(rows, shp_records(os.path.join(src, "ne_10m_populated_places_simple.shp"))):
        lon, lat = parts[0][0]
        try:
            pop = float(row.get("pop_max") or 0)
        except ValueError:
            pop = 0
        if pop < 50000:
            continue
        fx = (lon + 180.0) / 360.0 * W - 0.5
        fy = (90.0 - lat) / 180.0 * H - 0.5
        k = (pop / 1.0e6) ** 0.7 * 0.55
        sig = 0.45 + 0.35 * min(1.0, (pop / 1.0e7) ** 0.5)
        for j in range(-2, 3):
            for i in range(-2, 3):
                x, y = int(round(fx)) + i, int(round(fy)) + j
                if 0 <= y < H:
                    x %= W
                    d2 = (x - fx) ** 2 + (y - fy) ** 2
                    acc[y][x] += k * math.exp(-d2 / (2 * sig * sig))
    out = []
    for y in range(H):
        for x in range(W):
            v = acc[y][x]
            v = 1 - math.exp(-v * 0.8)          # soft knee
            out.append(min(15, int(v * 15 + 0.5)))
    return out


# ----------------------------------------------------------------------- RLE --

def packbits(data):
    out = bytearray()
    i, n = 0, len(data)
    lit = []

    def flush():
        while lit:
            chunk = lit[:128]
            del lit[:128]
            out.append(len(chunk) - 1)
            out.extend(chunk)

    while i < n:
        j = i
        while j < n and data[j] == data[i] and j - i < 130:
            j += 1
        if j - i >= 3:
            flush()
            out.append(j - i + 125)
            out.append(data[i])
            i = j
        else:
            lit.append(data[i])
            i += 1
    flush()
    return bytes(out)


def unpack(src, n):
    out = bytearray()
    i = 0
    while len(out) < n:
        c = src[i]
        i += 1
        if c < 128:
            out.extend(src[i:i + c + 1])
            i += c + 1
        else:
            out.extend(bytes([src[i]]) * (c - 125))
            i += 1
    return bytes(out)


def c_array(name, data):
    lines = ["static const uint8_t %s[%d] = {" % (name, len(data))]
    for k in range(0, len(data), 20):
        lines.append("    " + ",".join(str(b) for b in data[k:k + 20]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    src = sys.argv[1]
    land_big = land_layer(src)
    land = [min(15, (v * 15 + 127) // 255) for v in land_big.resize((W, H), Image.BOX).getdata()]
    tint, pal = tint_layer(src, land_big)
    lights = lights_layer(src)
    # lights only where there is land
    lights = [l if land[k] else 0 for k, l in enumerate(lights)]

    layers = [("MAP_LAND", bytes(land)), ("MAP_TINT", bytes(tint)), ("MAP_LIGHTS", bytes(lights))]
    parts = []
    total = 0
    for name, raw in layers:
        rle = packbits(raw)
        assert unpack(rle, len(raw)) == raw
        total += len(rle)
        parts.append(c_array(name, rle))
        print("%-10s %6d bytes (raw %d)" % (name, len(rle), len(raw)))
    print("total      %6d bytes" % total)

    pal_c = ",\n    ".join(", ".join("0x%02X%02X%02X" % c for c in pal[k:k + 6])
                           for k in range(0, len(pal), 6))
    with open(OUT, "w") as f:
        f.write("/*\n * GENERATED by faces/face_mundo/tools/gen_map.py from Natural Earth\n"
                " * (public domain): do not edit. Layers and coding in the script.\n */\n"
                "#pragma once\n\n#include <stdint.h>\n\n"
                "#define MAP_W %d\n#define MAP_H %d\n#define MAP_NPAL %d\n\n" % (W, H, NPAL))
        f.write("/* the land's colours, MAP_TINT's 1..%d */\n" % NPAL)
        f.write("static const uint32_t MAP_PAL[MAP_NPAL] = {\n    %s,\n};\n\n" % pal_c)
        f.write("\n\n".join(parts) + "\n")
    print("wrote", os.path.relpath(OUT))


if __name__ == "__main__":
    main()
