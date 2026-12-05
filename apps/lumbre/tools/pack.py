"""Builds lumbre.pak: every picture of the game, from the scripts here.

    python3 apps/lumbre/tools/pack.py [out.pak]     # default apps/lumbre/assets/lumbre.pak

The scripts are P4OS's (apps/lumbre there), drawn at px.SCALE = 0.625 of
their size: a cell of 20 px instead of 32, which the watch shows x2.

The format (little endian), read by main/lb_pack.c:

    "LUMB" u16 version u16 count
    count x { char name[24]; u32 offset; u32 size }
    entry: a set of frames
        u16 n, u16 fw, u16 fh, i16 ax, i16 ay, u16 flags
        n x frame { i16 x, i16 y, u16 w, u16 h, u32 data, u8 nglow, u8 pad[3],
                    4 x glow { i16 x, i16 y, u8 r, u8 R, u8 G, u8 B } }
        data: w*h RGB565, then w*h bytes (0 clear, 1 lit by the scene, 2 glows)

(fw, fh) is the frame before cropping, (ax, ay) its anchor: the feet of a
figure, the bottom centre of a prop, the corner of a tile. A frame's
(x, y) is where its crop sits in the full frame.
"""
import os
import struct
import sys
import time

import numpy as np

import px

px.SCALE = 0.625            # before the modules below size themselves

import rig
import tiles
import props
import props2
import heroes
import monsters
import beasts
import bosses

VERSION = 2                 # 2: AmoledOS, 20 px cells
FL_TILE = 1


class Entry:
    def __init__(self, name, frames, anchor, flags=0, crop=True):
        assert len(name) < 24, name
        self.name = name
        self.frames = frames          # list of (rgba, emissive mask, glows)
        self.anchor = anchor
        self.flags = flags
        self.crop = crop

    def blob(self):
        h, w = self.frames[0][0].shape[:2]
        head = struct.pack('<HHHhhH', len(self.frames), w, h, int(round(self.anchor[0])),
                           int(round(self.anchor[1])), self.flags)
        fh_size = 16 + 4 * 8
        data = b''
        fheads = b''
        base = len(head) + fh_size * len(self.frames)
        for rgba, em, glows in self.frames:
            a = rgba[..., 3] > 0
            if self.crop and a.any():
                ys, xs = np.where(a)
                x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
            elif self.crop:
                x0, x1, y0, y1 = 0, 1, 0, 1
            else:
                x0, x1, y0, y1 = 0, w, 0, h
            c = rgba[y0:y1, x0:x1].astype(np.uint32)
            m = a[y0:y1, x0:x1]
            e = em[y0:y1, x0:x1] if em is not None else np.zeros_like(m)
            v = ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)
            fl = np.where(m, np.where(e, 2, 1), 0).astype(np.uint8)
            pix = v.astype('<u2').tobytes() + fl.tobytes()
            if len(pix) % 2:
                pix += b'\0'
            g = list(glows)[:4]
            gb = b''.join(struct.pack('<hhBBBB', int(round(gx)), int(round(gy)), int(min(255, gr)), *gc)
                          for (gx, gy, gr, gc) in g)
            gb += b'\0' * (32 - len(gb))
            fheads += struct.pack('<hhHHIB3x', int(x0), int(y0), int(x1 - x0), int(y1 - y0),
                                  base + len(data), len(g)) + gb
            data += pix
        return head + fheads + data


def spr(s):
    """A Sprite to (rgba, emissive, glows in pixels)."""
    return (s.render(), s.emissive_mask(), [(g[0] * s.k, g[1] * s.k, g[2] * s.k, g[3]) for g in s.glow])


def raw(rgba):
    return (rgba, None, [])


def figure_anchor(k, cx=21.0, ground=44.0):
    return (cx * k * px.SCALE, ground * k * px.SCALE)


def build():
    E = []
    # heroes
    for name, fn in heroes.CLASSES.items():
        short = {'guardian': 'guard', 'shade': 'shade', 'witch': 'witch', 'lamplighter': 'lamp'}[name]
        an = {
            'idle': [fn(rig.idle(i)) for i in range(6)],
            'move': [fn(rig.walk(i)) for i in range(6)],
            'attack': [fn(rig.attack(i)) for i in range(5)],
            'cast': [fn(rig.cast(i)) for i in range(4)],
            'hurt': [fn(rig.hurt(0))],
            'death': [fn(rig.death(i)) for i in range(6)],
        }
        for a, frames in an.items():
            E.append(Entry('h.%s.%s' % (short, a), [spr(f) for f in frames], figure_anchor(heroes.K)))
    # monsters
    for name, fn in beasts.BESTIARY.items():
        an = fn()
        for a, frames in an.items():
            E.append(Entry('m.%s.%s' % (name, a), [spr(f) for f in frames], figure_anchor(beasts.K)))
    for name, fn in bosses.BOSSES.items():
        an = fn()
        for a, frames in an.items():
            E.append(Entry('b.%s.%s' % (name, a), [spr(f) for f in frames], figure_anchor(bosses.K, 24 if name == 'mycel' else 21, 45 if name == 'mycel' else 44)))
    # the themes' tiles, uncropped
    for th in tiles.THEMES:
        E.append(Entry('t.%s' % th.name, [raw(t) for t in tiles.theme_tiles(th)], (0, 0), FL_TILE, crop=False))
    E.append(Entry('t.water', [raw(tiles.liquid('water', f)) for f in range(4)], (0, 0), FL_TILE, crop=False))
    E.append(Entry('t.lava', [raw(tiles.liquid('lava', f)) for f in range(4)], (0, 0), FL_TILE, crop=False))

    def prop(name, frames):
        f0 = frames[0]
        E.append(Entry('p.' + name, [spr(f) for f in frames], (f0.w / 2, f0.h)))

    prop('torch', [props.torch(i) for i in range(6)])
    prop('candles', [props.candles(i) for i in range(6)])
    prop('coffin', [props.coffin()])
    prop('bones', [props.bones(v) for v in range(4)])
    prop('alcove', [props.skull_alcove()])
    E.append(Entry('p.cobweb', [raw(props.cobweb(0)), raw(props.cobweb(1))], (tiles.T / 2, tiles.T)))
    prop('stairs', [props.stairs_down()])
    prop('door', [props.door(False), props.door(True)])
    prop('chest', [props.chest(False), props.chest(True)])
    prop('urn', [props.urn(0), props.urn(1)])
    prop('pillar', [props.pillar()])
    prop('shrooms', [props2.shrooms(i, 0) for i in range(4)])
    prop('shrooms2', [props2.shrooms(i, 1) for i in range(4)])
    prop('crystals', [props2.crystals(0)])
    prop('stalagmite', [props2.stalagmite()])
    prop('roots', [props2.roots()])
    prop('column', [props2.broken_column()])
    prop('statue', [props2.statue()])
    prop('weed', [props2.weed_wall()])
    prop('shells', [props2.shells()])
    prop('anvil', [props2.anvil()])
    prop('brazier', [props2.brazier(i) for i in range(6)])
    prop('chains', [props2.chains()])
    prop('barrel', [props2.barrel()])
    prop('crate', [props2.crate()])
    prop('campfire', [props2.campfire(i) for i in range(6)])
    prop('altar', [props2.altar(i) for i in range(6)])
    # items: one entry, a frame each, in the order of lb_items.c
    items = [props2.potion(c) for c in range(6)] + [props2.scroll(c) for c in range(3)] + \
            [props2.weapon(k) for k in ('sword', 'axe', 'mace', 'daggers', 'staff', 'hammer')] + \
            [props2.armour(k) for k in ('leather', 'mail', 'plate', 'robe')] + \
            [props2.ring(c) for c in range(4)] + [props2.gold_pile(), props2.ember_item()]
    E.append(Entry('items', [spr(f) for f in items], (12 * px.SCALE, 24 * px.SCALE), crop=False))
    icons = ['bash', 'guard', 'vanish', 'blink', 'fire', 'frost', 'flare', 'lantern', 'bag', 'wait', 'stairs',
             'pickup']
    E.append(Entry('icons', [spr(props2.icon(k)) for k in icons], (16 * px.SCALE, 16 * px.SCALE), crop=False))
    E.append(Entry('logo', [spr(props2.logo(i)) for i in range(6)], (0, 0)))
    return E


def write(path, E):
    blobs = [e.blob() for e in E]
    head = b'LUMB' + struct.pack('<HH', VERSION, len(E))
    off = len(head) + len(E) * 32
    dirb = b''
    for e, b in zip(E, blobs):
        dirb += e.name.encode().ljust(24, b'\0') + struct.pack('<II', off, len(b))
        off += len(b)
        off += (-off) % 4
    with open(path, 'wb') as f:
        f.write(head + dirb)
        for b in blobs:
            f.write(b)
            pad = (-f.tell()) % 4
            f.write(b'\0' * pad)


if __name__ == '__main__':
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', 'assets', 'lumbre.pak')
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    t0 = time.time()
    E = build()
    write(out, E)
    print('%s: %d entries, %d KB, %.1f s' % (out, len(E), os.path.getsize(out) // 1024, time.time() - t0))
