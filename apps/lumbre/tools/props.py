"""Things in the dungeon: torches, candles, coffins, bones, doors, stairs.

Props are sprites anchored at the bottom centre of their cell, like the
figures. Those that burn carry a `glow` entry: the engine puts a light there.
Flames are animated (6 frames) and emissive: their colours ignore the light.
"""
import math

import numpy as np

import px
from px import Mat, Sprite, polar, hash2

IRON = Mat('#4f5262', n=5, spec=0.5, shine=8, ambient=0.25)
WOOD = Mat('#6a4528', n=5, ambient=0.25)
WOOD_D = Mat('#4c311f', n=5, ambient=0.25)
WAX = Mat('#e8dcc0', n=4, ambient=0.45)
BONE = Mat('#d8cdb4', n=5, ambient=0.32)
STONE = Mat('#6a6576', n=6, ambient=0.2, spread=0.6)
STONE_L = Mat('#7d7788', n=6, ambient=0.2, spread=0.6)
GOLD = Mat('#d9a840', n=5, spec=0.7, shine=8, ambient=0.3)
CLAY = Mat('#8a5a3e', n=5, ambient=0.25)
FLAME = Mat('#ff9a3c', emissive=True, contour=False,
            cols=[(196, 60, 30), (246, 120, 40), (255, 182, 70), (255, 232, 150), (255, 252, 230)])
WEB = (190, 190, 205, 150)


def flame(s, base, size, i, seed=0, lean=0.0):
    """A flame of 6 frames: a teardrop whose tip wanders, a hot core."""
    t = i / 6 * 2 * math.pi
    sway = math.sin(t + seed) * 0.8 + math.sin(t * 2 + seed * 3) * 0.4 + lean
    h = size * (1.0 + 0.15 * math.sin(t * 2 + seed))
    bx, by = base
    w = size * 0.42
    pts = [(bx - w, by), (bx - w * 0.9, by - h * 0.35), (bx - w * 0.3 + sway * 0.4, by - h * 0.75),
           (bx + sway, by - h), (bx + w * 0.4 + sway * 0.5, by - h * 0.62), (bx + w, by - h * 0.25),
           (bx + w * 0.7, by + w * 0.4), (bx - w * 0.6, by + w * 0.5)]
    s.newgroup()
    s.poly(pts, FLAME, bevel=size * 0.35, normal=(0, 0, 1))
    # the core: always the hottest steps
    s.newgroup()
    core = [(bx - w * 0.45, by), (bx + sway * 0.4, by - h * 0.55), (bx + w * 0.45, by),
            (bx, by + w * 0.3)]
    m = s.poly_mask(core)
    s.mat[m] = s._mid(FLAME)
    s.bias[m] = 0.6
    s.N[m] = (0, 0, 1)
    s.glow.append((bx, by - h * 0.4, size, (255, 160, 70)))


def torch(i):
    """A torch in an iron sconce, for a wall's face (32 x 32, the face's
    own cell)."""
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(13.5, 22), (18.5, 22), (17.5, 25), (14.5, 25)], IRON, bevel=1)
    s.capsule((16, 25), (16, 29), 0.9, 0.9, IRON)
    s.newgroup()
    s.capsule((16, 21), (16, 14), 1.6, 1.3, WOOD)
    s.newgroup()
    s.ellipse((16, 14.5), 2.2, 1.6, Mat('#3a2a22', n=3))
    flame(s, (16, 14), 8.5, i)
    return s


def candles(i):
    s = Sprite(32, 32)
    spots = [(10, 27, 7, 0), (15, 29, 10, 1), (20, 26.5, 5, 2), (23, 29.5, 4, 3)]
    for x, y, h, k in sorted(spots, key=lambda q: q[1]):
        s.newgroup()
        s.capsule((x, y), (x, y - h), 1.4, 1.3, WAX)
        s.newgroup()
        s.capsule((x + 0.9, y - h + 0.5), (x + 1.0, y - h + 2.5 + k % 2), 0.5, 0.4, WAX)
        flame(s, (x, y - h - 0.5), 3.2, (i + k * 2) % 6, seed=k)
    # wax pooled at the foot
    s.newgroup()
    s.ellipse((16, 29.5), 9, 1.8, WAX, round_=0.4)
    return s


def coffin():
    """A stone sarcophagus seen from the front, 32 x 40: its lid and its
    front face."""
    s = Sprite(32, 40)
    s.newgroup()
    front = [(3, 22), (29, 22), (28, 37), (4, 37)]
    s.poly(front, STONE, bevel=1.5, normal=(0, 0.25, 1))
    s.newgroup()
    lid = [(2, 12), (30, 12), (30, 22.5), (2, 22.5)]
    s.poly(lid, STONE_L, bevel=2.2, normal=(0, -0.8, 0.6))
    # carved figure on the lid: a sword and a skull
    s.newgroup()
    s.ellipse((9, 17), 2.6, 2.4, STONE_L, round_=0.8, nz_boost=0.3)
    s.capsule((12, 17), (26, 17), 0.8, 0.8, STONE_L)
    s.capsule((14, 14.5), (14, 19.5), 0.7, 0.7, STONE_L)
    # carved panel on the front
    s.newgroup()
    s.poly([(7, 25), (25, 25), (24.5, 34), (7.5, 34)], STONE, bevel=1.2, normal=(0, 0.1, 1))
    m = s.poly_mask([(8.2, 26.2), (23.8, 26.2), (23.3, 32.8), (8.7, 32.8)])
    s.bias[m] -= 0.18
    s.px(16, 29, (40, 34, 50))
    return s


def bones(v):
    s = Sprite(32, 32)
    r = np.random.RandomState(40 + v)
    for k in range(3 + v % 3):
        s.newgroup()
        x, y = r.uniform(6, 26), r.uniform(12, 28)
        a = r.uniform(0, math.pi)
        l = r.uniform(4, 7)
        p0 = polar((x, y), a, l / 2)
        p1 = polar((x, y), a + math.pi, l / 2)
        s.capsule(p0, p1, 0.8, 0.8, BONE)
        s.disc(p0, 1.2, BONE)
        s.disc(p1, 1.2, BONE)
    if v % 2 == 0:
        s.newgroup()
        sx, sy = r.uniform(10, 22), r.uniform(16, 26)
        s.ellipse((sx, sy), 3.2, 2.8, BONE)
        s.newgroup()
        s.ellipse((sx + 0.8, sy + 2.2), 2.0, 1.2, BONE)
        s.px(sx - 0.4, sy - 0.2, (34, 26, 38))
        s.px(sx + 1.6, sy - 0.2, (34, 26, 38))
    return s


def skull_alcove():
    """A niche in a wall's face with a skull in it."""
    s = Sprite(32, 32)
    s.newgroup()
    m = s.poly_mask([(10, 24), (22, 24), (22, 14), (16, 10), (10, 14)])
    s._write(m, np.zeros_like(s.X), np.full_like(s.X, -0.6), np.full_like(s.X, 0.3),
             Mat('#1d1924', contour=False, cols=[(22, 18, 28), (29, 25, 36), (36, 31, 44)]))
    s.newgroup()
    s.ellipse((16, 19), 3.4, 3.0, BONE)
    s.newgroup()
    s.ellipse((16.4, 22.0), 2.2, 1.3, BONE)
    s.px(14.8, 19, (30, 22, 34))
    s.px(17.4, 19, (30, 22, 34))
    s.px(16.2, 20.6, (60, 50, 60))
    return s


def cobweb(corner=0):
    """A web in the upper corner of a wall's face, drawn as thin lines."""
    s = Sprite(32, 32)
    out = s.render()
    k = px.SCALE
    W = s.w
    cx, cy = (6 * k, 6 * k) if corner == 0 else (W - 7 * k, 6 * k)
    sgn = 1 if corner == 0 else -1
    for j in range(5):
        a = j / 4 * math.pi / 2
        for t in range(int(14 * k)):
            x = cx + sgn * math.cos(a) * t
            y = cy + math.sin(a) * t
            if 0 <= int(x) < W and 0 <= int(y) < W:
                out[int(y), int(x)] = WEB
    for ring in (4, 7, 10):
        for j in range(16):
            a = j / 15 * math.pi / 2
            x = cx + sgn * math.cos(a) * ring * k
            y = cy + math.sin(a) * ring * k + math.sin(j) * 0.5
            if 0 <= int(x) < W and 0 <= int(y) < W:
                out[int(y), int(x)] = WEB
    return out


def stairs_down():
    """A stairwell in the floor: a stone rim, steps going down into the
    dark, each narrower and darker than the one above."""
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(2, 3), (30, 3), (30, 31), (2, 31)], STONE_L, bevel=2.5, normal=(0, 0, 1))
    hole = [(5, 6), (27, 6), (27, 29), (5, 29)]
    m = s.poly_mask(hole)
    s._write(m, np.zeros_like(s.X), np.zeros_like(s.X), np.ones_like(s.X),
             Mat('#000', contour=False, cols=[(8, 6, 12)]))
    for k in range(5):
        s.newgroup()
        y = 6 + k * 4.2
        inset = k * 1.6
        dark = -0.16 * k
        s.poly([(5 + inset, y), (27 - inset, y), (27 - inset, y + 3.0), (5 + inset, y + 3.0)],
               STONE_L, bevel=0.8, normal=(0, -0.5, 0.85), bias=dark)
        s.newgroup()
        s.poly([(5 + inset, y + 3.0), (27 - inset, y + 3.0), (27 - inset, y + 4.2),
                (5 + inset, y + 4.2)], STONE, bevel=0.3, normal=(0, 0.7, 0.7), bias=dark - 0.2)
    return s


def door(open_=False):
    """A plank door in a wall's face (32 x 32)."""
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(5, 32), (5, 11), (9, 6), (23, 6), (27, 11), (27, 32)], STONE, bevel=1.5)
    if open_:
        s.newgroup()
        m = s.poly_mask([(7.5, 32), (7.5, 11.5), (10.5, 8), (21.5, 8), (24.5, 11.5), (24.5, 32)])
        s._write(m, np.zeros_like(s.X), np.zeros_like(s.X), np.ones_like(s.X),
                 Mat('#0e0c14', contour=False, cols=[(10, 8, 14), (14, 12, 20)]))
        s.newgroup()
        s.poly([(7.5, 32), (7.5, 11.5), (10.5, 8), (11.5, 9), (11.5, 32)], WOOD_D, bevel=0.8)
        return s
    for k in range(4):
        s.newgroup()
        x0 = 7.5 + k * 4.25
        s.poly([(x0, 32), (x0, 9 if 0 < k < 3 else 11.5), (x0 + 4.25, 9 if 0 < k < 3 else 11.5),
                (x0 + 4.25, 32)], WOOD if k % 2 else WOOD_D, bevel=1.0,
               normal=(0, 0, 1))
    for y in (14, 26):
        s.newgroup()
        s.capsule((8, y), (24, y), 0.9, 0.9, IRON)
    s.newgroup()
    s.disc((21, 20), 1.3, IRON)
    s.px(21, 21, (220, 200, 160))
    return s


def chest(open_=False):
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(6, 18), (26, 18), (26, 29), (6, 29)], WOOD, bevel=1.4, normal=(0, 0.2, 1))
    s.newgroup()
    if not open_:
        s.poly([(5.5, 12.5), (26.5, 12.5), (26.5, 18.5), (5.5, 18.5)], WOOD_D, bevel=1.8,
               normal=(0, -0.7, 0.7), curve=3.0, curve_axis=((16, 15.5), (1, 0)))
    else:
        s.poly([(5.5, 6), (26.5, 6), (26.5, 12.5), (5.5, 12.5)], WOOD_D, bevel=1.2, normal=(0, 0.3, 1))
        s.newgroup()
        s.poly([(7, 17), (25, 17), (25, 19), (7, 19)], GOLD, bevel=0.8)
        s.glow.append((16, 16, 3, (255, 200, 90)))
    for x in (9, 23):
        s.newgroup()
        s.capsule((x, 13 if not open_ else 18), (x, 29), 0.9, 0.9, IRON)
    s.newgroup()
    s.poly([(14.5, 17), (17.5, 17), (17.5, 21), (14.5, 21)], GOLD, bevel=0.8)
    return s


def urn(v=0):
    s = Sprite(32, 32)
    s.newgroup()
    s.ellipse((16, 22), 6.0, 7.0, CLAY)
    s.newgroup()
    s.capsule((16, 15), (16, 13), 3.2, 3.4, CLAY)
    s.newgroup()
    s.ellipse((16, 12.8), 3.8, 1.3, Mat('#2a1c1a', n=2))
    s.newgroup()
    s.capsule((10.4, 21), (21.6, 21), 0.7, 0.7, Mat('#c9a050', n=4))
    if v:
        s.erase(s.poly_mask([(19, 13), (23, 16), (21, 19), (18, 15)]))
    return s


def pillar():
    """A round pillar standing in a room, 32 x 64: it covers the cell above."""
    s = Sprite(32, 64)
    s.newgroup()
    s.poly([(6, 58), (26, 58), (26, 63), (6, 63)], STONE, bevel=1.5)
    s.newgroup()
    s.poly([(9, 8), (23, 8), (23, 58), (9, 58)], STONE_L, bevel=7.0, curve=7.0,
           curve_axis=((16, 30), (0, 1)))
    s.newgroup()
    s.poly([(6, 2), (26, 2), (26, 9), (6, 9)], STONE, bevel=1.5)
    return s


if __name__ == '__main__':
    import sys
    fr = [torch(i).render() for i in range(6)] + [candles(i).render() for i in range(2)] + \
         [bones(0).render(), bones(1).render(), skull_alcove().render(), cobweb(0), cobweb(1),
          stairs_down().render(), door().render(), door(True).render(), chest().render(),
          chest(True).render(), urn().render(), urn(1).render()]
    im = px.sheet(fr, cols=10, scale=4, bg=(60, 56, 70, 255))
    im.save(sys.argv[1] if len(sys.argv) > 1 else '/tmp/props.png')
    px.sheet([coffin().render(), pillar().render()[:40]], scale=4, bg=(60, 56, 70, 255)).save(
        (sys.argv[1] if len(sys.argv) > 1 else '/tmp/props.png').replace('.png', '2.png'))
