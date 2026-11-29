#!/usr/bin/env python3
"""
GECKO - the game's pack: assets/gecko.pak (and gecko.pak.1, .2... when it
passes 7 MB: the portal and the Store take 8 MB a file; the game reads the
parts as one file).

    GKPK, u16 version, u16 entries, then 48 bytes an entry:
      name[24], u8 type, u8 flags, u16 w, u16 h, i16 ax, i16 ay, u16 extra,
      u32 offset, u32 compressed size, u32 raw size
    then the data, one LZ4 block an entry (pack_face.py has the codec).

Types:
    1 GECKO   2 bytes a pixel: alpha4 << 4 | region id, light (196 = the
              palette's colour as it is); (ax, ay) where the feet are
    2 SKINS   'extra' skins of 56 bytes: name[8], 16 colours RGB888 by id
    3 TEX     8-bit indices, w x h (a causeway texture, a wall's, the
              ground's, a mip level each; a horizon: index 0 is the sky)
    4 PAL     256 colours RGB888
    5 SPRITE  3 bytes a pixel: RGB565 little-endian, alpha; (ax, ay) the
              foot; 'extra' its pixels a metre

    python3 tools/pack_assets.py
"""
import os
import struct
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pack_face import SKINS, lz4_compress, lz4_decompress, palette  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GECKO = os.path.join(ROOT, 'assets', 'gecko')
OUT = os.path.join(ROOT, 'assets', 'gecko.pak')
PART = 7 * 1024 * 1024
VERSION = 1
T_GECKO, T_SKINS, T_TEX, T_PAL, T_SPRITE = 1, 2, 3, 4, 5
WORLD = os.path.join(ROOT, 'assets', 'world')
THEMES = ['jungle', 'temple', 'desert']
MIPS = 5

# the game camera's projection of the gecko's feet (the world's origin):
# x = 184, y = 132 + 300 * 2.5 / 4
FEET = (184.0, 319.5)

ANIMS = [('run_c', 8), ('run_l', 8), ('run_r', 8), ('jump', 6), ('slide', 4), ('fall', 6),
         ('crash', 4), ('cheer', 6), ('idle', 4)]

entries = []


def add(name, typ, w, h, ax, ay, raw, extra=0, flags=0):
    assert len(name) < 24, name
    c = lz4_compress(raw)
    assert lz4_decompress(c, len(raw)) == raw
    entries.append(dict(name=name, typ=typ, w=w, h=h, ax=ax, ay=ay, extra=extra, flags=flags, c=c, raw=len(raw)))


def gecko_frame(name):
    lt = np.array(Image.open(os.path.join(GECKO, name + '_light.png')).convert('RGBA')).astype(np.int32)
    idp = np.array(Image.open(os.path.join(GECKO, name + '_id.png')).convert('L')).astype(np.int32)
    alpha, light = lt[..., 3], lt[..., 0]
    ids = (idp + 8) // 16
    ids[alpha == 0] = 0
    miss = (alpha > 0) & (ids == 0)
    if miss.any():
        pad = np.pad(ids, 1)
        for y, x in zip(*np.nonzero(miss)):
            win = pad[y:y + 3, x:x + 3].ravel()
            win = win[win > 0]
            ids[y, x] = int(np.bincount(win).argmax()) if len(win) else 1
    a4 = (alpha + 8) // 17
    ids[a4 == 0] = 0
    ys, xs = np.nonzero(a4)
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    b0 = ((a4[y0:y1, x0:x1] << 4) | ids[y0:y1, x0:x1]).astype(np.uint8)
    b1 = np.where(a4[y0:y1, x0:x1] > 0, light[y0:y1, x0:x1], 0).astype(np.uint8)
    raw = np.stack([b0, b1], axis=-1).tobytes()
    ax, ay = int(round(FEET[0] - x0)), int(round(FEET[1] - y0))
    add('g_' + name, T_GECKO, int(x1 - x0), int(y1 - y0), ax, ay, raw)


def skins():
    raw = bytearray()
    for name, sk in SKINS:
        raw += struct.pack('<8s', name.encode())
        for c in palette(sk):
            raw += bytes(((c >> 16) & 255, (c >> 8) & 255, c & 255))
    add('skins', T_SKINS, 0, 0, 0, 0, bytes(raw), extra=len(SKINS))


def tex_entries(theme):
    """the world's textures, quantised together to its 256 colours, a mip
    level each; the curb also turned for east-west runs. In the textures the
    first row is the south (v grows north), so the top views flip"""
    d = os.path.join(WORLD, theme)
    src = {}
    for name in ('pave', 'curb', 'junc', 'face'):
        im = Image.open(os.path.join(d, 'tex_%s.png' % name)).convert('RGB').resize((128, 128), Image.LANCZOS)
        src[name] = im if name == 'face' else im.transpose(Image.FLIP_TOP_BOTTOM)
    src['curb_ew'] = src['curb'].transpose(Image.ROTATE_90)
    g = Image.open(os.path.join(d, 'tex_ground.png')).convert('RGB').resize((256, 256), Image.LANCZOS)
    src['ground'] = g.transpose(Image.FLIP_TOP_BOTTOM)
    # every mip level joins the palette's sample, so the small ones keep their colours
    sample = Image.new('RGB', (256, 256 * 2 + 128 * 6))
    sample.paste(src['ground'], (0, 0))
    sample.paste(src['ground'].resize((128, 128), Image.LANCZOS), (0, 256))
    y = 512
    for k in ('pave', 'curb', 'curb_ew', 'junc', 'face'):
        sample.paste(src[k], (0, y))
        sample.paste(src[k].resize((64, 64), Image.LANCZOS), (128, y))
        y += 128
    pal_img = sample.quantize(256, method=Image.MEDIANCUT, dither=Image.NONE)
    pal = pal_img.getpalette()[:768]
    pal += [0] * (768 - len(pal))
    add('%s_pal' % theme, T_PAL, 256, 1, 0, 0, bytes(pal))
    order = [('t1', 'pave'), ('t2', 'curb'), ('t3', 'curb_ew'), ('t4', 'junc'), ('face', 'face'), ('ground', 'ground')]
    for key, name in order:
        im = src[name]
        for m in range(MIPS):
            s = im.size[0] >> m
            lv = im if m == 0 else im.resize((s, s), Image.LANCZOS)
            q = lv.quantize(palette=pal_img, dither=Image.NONE)
            add('%s_%s_%d' % (theme, key, m), T_TEX, s, s, 0, 0, bytes(q.tobytes()))


def pano_entry(theme):
    im = Image.open(os.path.join(WORLD, theme, 'pano.png')).convert('RGBA')
    a = np.array(im)
    rgb = Image.fromarray(a[..., :3])
    q = rgb.quantize(255, method=Image.MEDIANCUT, dither=Image.NONE)
    idx = np.array(q).astype(np.int32) + 1          # 1..255
    idx[a[..., 3] < 128] = 0                         # 0: the sky shows
    pal = [0, 0, 0] + q.getpalette()[:765]
    pal += [0] * (768 - len(pal))
    add('%s_ppal' % theme, T_PAL, 256, 1, 0, 0, bytes(pal))
    add('%s_pano' % theme, T_TEX, im.width, im.height, 0, 0, idx.astype(np.uint8).tobytes())


def sprite_entry(key, path, meta):
    im = np.array(Image.open(path).convert('RGBA')).astype(np.int32)
    ys, xs = np.nonzero(im[..., 3] > 6)
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    c = im[y0:y1, x0:x1]
    c565 = ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)
    raw = np.stack([c565 & 255, c565 >> 8, c[..., 3]], axis=-1).astype(np.uint8).tobytes()
    ax, ay = int(round(meta['ax'] - x0)), int(round(meta['ay'] - y0))
    add(key, T_SPRITE, int(x1 - x0), int(y1 - y0), ax, ay, raw, extra=int(meta['ppm']))


def worlds():
    import json
    meta = json.load(open(os.path.join(WORLD, 'sprites.json')))
    for theme in THEMES:
        tex_entries(theme)
        pano_entry(theme)
        for n in ('ob_log', 'ob_rock', 'ob_beam', 'ob_block', 'scen0', 'scen1', 'scen2'):
            sprite_entry('%s_%s' % (theme, n), os.path.join(WORLD, theme, n + '.png'), meta['%s/%s' % (theme, n)])
    for i in range(8):
        sprite_entry('coin%d' % i, os.path.join(WORLD, 'coin%d.png' % i), meta['coin%d' % i])


def write():
    head = 8 + 48 * len(entries)
    off = head
    tab = bytearray()
    for e in entries:
        tab += struct.pack('<24sBBHHhhHIII', e['name'].encode(), e['typ'], e['flags'], e['w'], e['h'],
                           e['ax'], e['ay'], e['extra'], off, len(e['c']), e['raw'])
        off += len(e['c'])
    data = b'GKPK' + struct.pack('<HH', VERSION, len(entries)) + bytes(tab) + b''.join(e['c'] for e in entries)
    for k in range(1, 8):          # old parts go
        p = '%s.%d' % (OUT, k)
        if os.path.exists(p):
            os.remove(p)
    parts = [data[i:i + PART] for i in range(0, len(data), PART)]
    for k, chunk in enumerate(parts):
        with open(OUT if k == 0 else '%s.%d' % (OUT, k), 'wb') as fh:
            fh.write(chunk)
    return len(data), len(parts)


def main():
    raw_gecko = 0
    for name, n in ANIMS:
        for i in range(n):
            gecko_frame('%s%d' % (name, i))
    raw_gecko = sum(e['raw'] for e in entries)
    comp_gecko = sum(len(e['c']) for e in entries)
    skins()
    n0 = len(entries)
    worlds()
    comp_world = sum(len(e['c']) for e in entries[n0:])
    raw_world = sum(e['raw'] for e in entries[n0:])
    size, parts = write()
    print('the worlds: %d entries, %.0f KB raw, %.0f KB packed' % (len(entries) - n0, raw_world / 1024, comp_world / 1024))
    print('assets/gecko.pak: %.0f KB in %d part(s); the gecko %d frames, %.0f KB raw, %.0f KB packed' % (
        size / 1024, parts, sum(n for _, n in ANIMS), raw_gecko / 1024, comp_gecko / 1024))


if __name__ == '__main__':
    main()
