#!/usr/bin/env python3
"""Criaturas - packs the Blender renders into criaturas.pak, the one file the
watch reads (main/cr_pak.c has the reader).

    python3 apps/criaturas/tools/pack_assets.py      # -> assets/criaturas.pak
                                                      #    and assets/card/ (in parts)

Reads assets/render/meta.json (tools/blender/cr_creatures.py --all and
cr_scene.py write it). Three kinds of entry:

  LID   a creature or an egg: per pixel two bytes, `light` (the shading on
        grey, 196 = full sun) and `id << 4 | alpha` (alpha in 0..15). A pixel
        with id 0 is the shadow on the ground, its alpha how dark. The watch
        paints palette[element][id] * light / 196.
  RGBA  final colour (the essence, the island): RGB565 little endian + alpha.
  BLOB  bytes: `pal` (10 elements x 16 regions x RGB, from cr_compose.py) and
        `nests` (6 x int16 x, y: where each nest lands on the island image).

Layout (little endian):
    "CRPK" u16 version u16 count
    count x entry (48 bytes, sorted by name):
        char name[26]  u8 type  u8 0  u16 w  u16 h  i16 ax  i16 ay  u32 off  u32 clen  u32 rawlen
    data: one LZ4 block per entry (apps/monsterhop/tools/lz4blk.c)
"""
import json
import os
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(os.path.dirname(ROOT))
RENDER = os.path.join(ROOT, 'assets', 'render')
OUT = os.path.join(ROOT, 'assets', 'criaturas.pak')
CARD = os.path.join(ROOT, 'assets', 'card')
PART = 7 * 1024 * 1024
LZ4 = '/tmp/cr_lz4blk'
LZ4_SRC = os.path.join(REPO, 'apps', 'monsterhop', 'tools', 'lz4blk.c')
NAME_LEN = 26
LID, RGBA, BLOB = 1, 2, 3

sys.path.insert(0, os.path.join(ROOT, 'tools', 'blender'))
import cr_compose  # noqa: E402

ORDER = ['fenix', 'dragon', 'kitsune', 'grifo', 'unicornio', 'kraken', 'hidra', 'manticora',
         'basilisco', 'yeti']


def lz4(data):
    if not os.path.exists(LZ4) or os.path.getmtime(LZ4) < os.path.getmtime(LZ4_SRC):
        subprocess.check_call(['cc', '-O2', '-o', LZ4, LZ4_SRC])
    return subprocess.run([LZ4], input=data, stdout=subprocess.PIPE, check=True).stdout


def crop(planes, have):
    """crop to the pixels in `have`; returns the planes and the offset"""
    ys, xs = np.nonzero(have)
    if not len(ys):
        return [p[:1, :1] for p in planes], 0, 0
    y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
    return [p[y0:y1, x0:x1] for p in planes], x0, y0


def lid_entry(name, m):
    li = np.asarray(Image.open(os.path.join(RENDER, name + '.png')).convert('RGBA')).astype(np.int32)
    ids = np.asarray(Image.open(os.path.join(RENDER, name + '_id.png')).convert('L')).astype(np.int32) // 16
    shp = os.path.join(RENDER, name + '_sh.png')
    sh = (np.asarray(Image.open(shp).convert('L')).astype(np.int32) if os.path.exists(shp)
          else np.zeros(ids.shape, np.int32))
    light = li[..., :3].mean(axis=2).round().astype(np.int32)
    a = li[..., 3]
    a4 = np.where(a > 0, np.clip(np.round(a * 15 / 255), 1, 15), 0).astype(np.int32)
    s4 = np.clip(np.round(sh * 15 / 255), 0, 15).astype(np.int32)
    body = a4 > 0
    b0 = np.where(body, np.clip(light, 0, 255), 0)
    b1 = np.where(body, (np.clip(ids, 1, 15) << 4) | a4, s4)
    (b0, b1), x0, y0 = crop([b0, b1], (b1 & 15) > 0)
    h, w = b0.shape
    raw = np.stack([b0, b1], axis=-1).astype(np.uint8).tobytes()
    return dict(type=LID, w=w, h=h, ax=m['ax'] - x0, ay=m['ay'] - y0, raw=raw)


def rgba_entry(name, m):
    im = np.asarray(Image.open(os.path.join(RENDER, name + '.png')).convert('RGBA')).astype(np.int32)
    (im,), x0, y0 = crop([im], im[..., 3] > 0)
    h, w = im.shape[:2]
    r, g, b, a = im[..., 0], im[..., 1], im[..., 2], im[..., 3]
    c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    raw = np.stack([c & 255, c >> 8, a], axis=-1).astype(np.uint8).tobytes()
    return dict(type=RGBA, w=w, h=h, ax=m['ax'] - x0, ay=m['ay'] - y0, raw=raw)


def main():
    with open(os.path.join(RENDER, 'meta.json')) as f:
        meta = json.load(f)
    ents = {}
    for name, m in sorted(meta.items()):
        if name.startswith('_'):
            continue
        if name.startswith('ess_') or name == 'island':
            ents[name] = rgba_entry(name, m)
        else:
            ents[name] = lid_entry(name, m)
    pal = bytearray()
    for sp in ORDER:
        p = cr_compose.palette(sp)
        pal += bytes(np.clip(p, 0, 255).astype(np.uint8).flatten())
    ents['pal'] = dict(type=BLOB, w=0, h=0, ax=0, ay=0, raw=bytes(pal))
    with open(os.path.join(RENDER, 'nests.json')) as f:
        nests = json.load(f)
    ents['nests'] = dict(type=BLOB, w=0, h=0, ax=0, ay=0,
                         raw=b''.join(struct.pack('<hh', x, y) for x, y in nests))
    names = sorted(ents)
    head = struct.pack('<4sHH', b'CRPK', 1, len(names))
    off = len(head) + 48 * len(names)
    table, blobs = b'', []
    for n in names:
        e = ents[n]
        c = lz4(e['raw'])
        assert len(n) < NAME_LEN, n
        table += struct.pack('<26sBBHHhhIII', n.encode(), e['type'], 0, e['w'], e['h'], e['ax'], e['ay'],
                             off, len(c), len(e['raw']))
        blobs.append(c)
        off += len(c)
    data = head + table + b''.join(blobs)
    with open(OUT, 'wb') as f:
        f.write(data)
    os.makedirs(CARD, exist_ok=True)
    for fn in os.listdir(CARD):
        if fn.startswith('criaturas.pak'):
            os.remove(os.path.join(CARD, fn))
    for i in range(0, len(data), PART):
        n = 'criaturas.pak' + ('.%d' % (i // PART) if i else '')
        with open(os.path.join(CARD, n), 'wb') as f:
            f.write(data[i:i + PART])
    raw = sum(len(e['raw']) for e in ents.values())
    print('criaturas.pak: %d entries, %.1f MB (%.1f MB raw), %d part(s)' %
          (len(names), len(data) / 1e6, raw / 1e6, (len(data) + PART - 1) // PART))


if __name__ == '__main__':
    main()
