#!/usr/bin/env python3
"""
GECKO - the watchface's pack: assets/face/*.png (tools/blender/face_renders.py)
into assets/face_gecko.pak. The format is in apps/gecko/README.md
("The watchface's pack"); this file is its reference implementation, and it
decodes what it wrote into assets/face_preview.png, every frame in every
skin, to prove it.

    python3 tools/pack_face.py
"""
import os
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'assets', 'face')
OUT = os.path.join(ROOT, 'assets', 'face_gecko.pak')
PREVIEW = os.path.join(ROOT, 'assets', 'face_preview.png')

CANVAS = 128
FLY = 24
LIGHT_ONE = 196          # light that shows a palette colour as it is

# name, frames, ms a frame, loops
POSES = [
    ('walk', 8, 90, 1),
    ('idle', 4, 260, 1),
    ('catch', 6, 70, 0),
    ('happy', 4, 150, 1),
    ('sleep', 2, 1400, 1),
    ('cling', 2, 110, 1),
    ('lick', 4, 150, 0),
]

# region ids: 1 back, 2 belly, 3 spots, 4 eye, 5 pupil and lid lines,
# 6 mouth, 7 tongue, 8 toe pads, 9 glint
FIXED = {5: 0x0C0A08, 6: 0x3A1A14, 7: 0xF07890, 9: 0xFFFFFF}
SKINS = [
    ('leopard', dict(back=0xF0BE48, belly=0xF8ECCE, spot=0x3A2614, eye=0xE89A1C, pad=0xF2D2AE)),
    ('day',     dict(back=0x52C83A, belly=0xE8EE9A, spot=0xD8301C, eye=0xE8B020, pad=0xC8E890)),
    ('crested', dict(back=0xD8782E, belly=0xF4DCB0, spot=0x7A3A16, eye=0xD86A18, pad=0xF0C090)),
    ('tokay',   dict(back=0x6A8CB8, belly=0xD8E2EE, spot=0xF08A30, eye=0xE8C030, pad=0xB8C8DC)),
]


def palette(sk):
    p = [0] * 16
    p[1], p[2], p[3], p[4], p[8] = sk['back'], sk['belly'], sk['spot'], sk['eye'], sk['pad']
    for k, v in FIXED.items():
        p[k] = v
    return p


# ---------------------------------------------------------------------------
# LZ4 block format (the standard one: the last 5 bytes are literals and no
# match starts in the last 12, so any LZ4 block decoder reads it)
# ---------------------------------------------------------------------------

def lz4_compress(src):
    n = len(src)
    out = bytearray()
    table = {}
    anchor = i = 0
    limit = n - 12

    def emit(lit_start, lit_end, off, mlen):
        lit = lit_end - lit_start
        out.append((min(lit, 15) << 4) | (0 if mlen is None else min(mlen - 4, 15)))
        if lit >= 15:
            r = lit - 15
            while r >= 255:
                out.append(255)
                r -= 255
            out.append(r)
        out.extend(src[lit_start:lit_end])
        if mlen is None:
            return
        out.extend(struct.pack('<H', off))
        if mlen - 4 >= 15:
            r = mlen - 4 - 15
            while r >= 255:
                out.append(255)
                r -= 255
            out.append(r)

    while i < limit:
        key = src[i:i + 4]
        cand = table.get(key)
        table[key] = i
        if cand is not None and i - cand <= 65535:
            m = 4
            while i + m < n - 5 and src[cand + m] == src[i + m]:
                m += 1
            emit(anchor, i, i - cand, m)
            for j in range(i + 1, min(i + m - 3, i + 16)):
                table[src[j:j + 4]] = j
            i += m
            anchor = i
        else:
            i += 1
    emit(anchor, n, 0, None)
    return bytes(out)


def lz4_decompress(src, rawlen):
    out = bytearray()
    i = 0
    while i < len(src):
        tok = src[i]
        i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out.extend(src[i:i + lit])
        i += lit
        if i >= len(src):
            break
        off = src[i] | (src[i + 1] << 8)
        i += 2
        m = (tok & 15) + 4
        if (tok & 15) == 15:
            while True:
                b = src[i]
                i += 1
                m += b
                if b != 255:
                    break
        for _ in range(m):
            out.append(out[-off])
    assert len(out) == rawlen, (len(out), rawlen)
    return bytes(out)


# ---------------------------------------------------------------------------
# Frames
# ---------------------------------------------------------------------------

def gecko_frame(name):
    lt = np.array(Image.open(os.path.join(SRC, name + '_light.png')).convert('RGBA')).astype(np.int32)
    idp = np.array(Image.open(os.path.join(SRC, name + '_id.png')).convert('L')).astype(np.int32)
    assert lt.shape[:2] == (CANVAS, CANVAS), name
    alpha = lt[..., 3]
    light = lt[..., 0]
    ids = (idp + 8) // 16
    ids[alpha == 0] = 0
    # edge pixels the light covers and the id pass missed: a neighbour's id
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
    return (int(x0), int(y0), int(x1 - x0), int(y1 - y0)), raw


def fly_frame(i):
    im = Image.open(os.path.join(SRC, 'fly%d.png' % i)).convert('RGBA')
    # rendered at 4x: reduced with premultiplied alpha
    arr = np.array(im).astype(np.float64)
    a = arr[..., 3:4] / 255.0
    pre = np.concatenate([arr[..., :3] * a, arr[..., 3:4]], axis=-1)
    n = pre.shape[0] // FLY
    small = pre.reshape(FLY, n, FLY, n, 4).mean(axis=(1, 3))
    al = small[..., 3]
    rgb = np.where(al[..., None] > 0, small[..., :3] / np.maximum(al[..., None], 1e-6) * 255.0, 0)
    rgb = np.clip(rgb, 0, 255).astype(np.int32)
    al = np.clip(al, 0, 255).astype(np.int32)
    c565 = ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)
    raw = np.stack([c565 & 255, c565 >> 8, al], axis=-1).astype(np.uint8).tobytes()
    return (0, 0, FLY, FLY), raw


def main():
    frames = []
    for name, n, _, _ in POSES:
        for i in range(n):
            frames.append(gecko_frame('%s%d' % (name, i)))
    flies = [fly_frame(i) for i in range(4)]

    head = 16
    pose_tab = 16 * len(POSES)
    skin_tab = 56 * len(SKINS)
    frame_tab = 16 * (len(frames) + len(flies))
    data_off = head + pose_tab + skin_tab + frame_tab
    blobs, table = [], []
    off = data_off
    for rect, raw in frames + flies:
        c = lz4_compress(raw)
        assert lz4_decompress(c, len(raw)) == raw
        table.append(struct.pack('<HHHHII', *rect, off, len(c)))
        blobs.append(c)
        off += len(c)
    out = bytearray()
    out += b'GKFC' + struct.pack('<HHBBBBHH', 1, CANVAS, len(POSES), len(SKINS), len(frames), len(flies),
                                 FLY, LIGHT_ONE)
    first = 0
    for name, n, ms, loop in POSES:
        out += struct.pack('<8sBBHB3x', name.encode(), first, n, ms, loop)
        first += n
    for name, sk in SKINS:
        out += struct.pack('<8s', name.encode())
        for c in palette(sk):
            out += bytes(((c >> 16) & 255, (c >> 8) & 255, c & 255))
    for t in table:
        out += t
    assert len(out) == data_off
    for b in blobs:
        out += b
    with open(OUT, 'wb') as fh:
        fh.write(out)
    raw_total = sum(len(r) for _, r in frames + flies)
    print('%s: %d bytes (%.1f KB), %d gecko frames + %d fly, raw %.0f KB' % (
        os.path.relpath(OUT, ROOT), len(out), len(out) / 1024, len(frames), len(flies), raw_total / 1024))
    preview(bytes(out))


# ---------------------------------------------------------------------------
# The proof: read the pack back as the watchface will
# ---------------------------------------------------------------------------

def preview(pak):
    assert pak[:4] == b'GKFC'
    ver, canvas, npose, nskin, nframe, nfly, fly, one = struct.unpack_from('<HHBBBBHH', pak, 4)
    p = 16
    poses = []
    for _ in range(npose):
        name, first, n, ms, loop = struct.unpack_from('<8sBBHB3x', pak, p)
        poses.append((name.rstrip(b'\0').decode(), first, n))
        p += 16
    skins = []
    for _ in range(nskin):
        name = pak[p:p + 8].rstrip(b'\0').decode()
        pal = [tuple(pak[p + 8 + k * 3:p + 11 + k * 3]) for k in range(16)]
        skins.append((name, pal))
        p += 56
    ftab = []
    for _ in range(nframe + nfly):
        ftab.append(struct.unpack_from('<HHHHII', pak, p))
        p += 16
    nxt = [ftab[k + 1][4] if k + 1 < len(ftab) else len(pak) for k in range(len(ftab))]
    S = canvas
    cols = nframe
    sheet = Image.new('RGB', (S * cols, S * nskin + fly * 2), (40, 46, 52))
    bg = np.array([168, 178, 188], np.float64)
    for si, (sname, pal) in enumerate(skins):
        palf = np.array(pal, np.float64)
        for k in range(nframe):
            x, y, w, h, off, clen = ftab[k]
            raw = lz4_decompress(pak[off:off + clen], w * h * 2)
            px = np.frombuffer(raw, np.uint8).reshape(h, w, 2).astype(np.int32)
            ids, a = px[..., 0] & 15, (px[..., 0] >> 4) * 17
            col = np.clip(palf[ids] * (px[..., 1:2] / one), 0, 255)
            canvas_px = np.tile(bg, (S, S, 1))
            al = a[..., None] / 255.0
            canvas_px[y:y + h, x:x + w] = col * al + canvas_px[y:y + h, x:x + w] * (1 - al)
            sheet.paste(Image.fromarray(canvas_px.astype(np.uint8)), (k * S, si * S))
    for j in range(nfly):
        x, y, w, h, off, clen = ftab[nframe + j]
        raw = lz4_decompress(pak[off:off + clen], w * h * 3)
        px = np.frombuffer(raw, np.uint8).reshape(h, w, 3).astype(np.int32)
        c = px[..., 0] | (px[..., 1] << 8)
        rgb = np.stack([(c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3], axis=-1)
        al = px[..., 2:3] / 255.0
        tile = rgb * al + bg * (1 - al)
        big = Image.fromarray(tile.astype(np.uint8)).resize((fly * 2, fly * 2), Image.NEAREST)
        sheet.paste(big, (j * fly * 2 + 8, S * nskin))
    sheet.save(PREVIEW)
    print(os.path.relpath(PREVIEW, ROOT), 'from the pack:', [p[0] for p in poses], [s[0] for s in skins])


if __name__ == '__main__':
    sys.exit(main())
