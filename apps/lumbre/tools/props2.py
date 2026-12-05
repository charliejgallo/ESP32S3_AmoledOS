"""The other themes' things, the items, the HUD's icons and the title.

Caves:    glowing mushrooms, crystals, a stalagmite, roots on a wall
Flooded:  a broken column, a drowned statue, weed on a wall, shells
Forge:    an anvil, a brazier, chains on a wall, a barrel, a crate
Shared:   the campfire of the camp, the altar of the Ascua
Items:    potions, scrolls, weapons, armour, rings, gold, embers (24 x 24)
HUD:      the abilities and the buttons (32 x 32)
"""
import math

import numpy as np

import px
from px import Mat, Sprite, polar, lerp
import props
from props import FLAME, IRON, WOOD, WOOD_D, STONE, STONE_L, GOLD, flame

# ---- caves ----------------------------------------------------------------------

STALK = Mat('#d8ccb4', n=4, ambient=0.35)


def shrooms(i, hue=0):
    """A cluster of glowing mushrooms; hue 0 cyan, 1 violet. 4 frames: the
    glow breathes."""
    s = Sprite(32, 32)
    cols = [[(40, 120, 140), (70, 190, 200), (140, 240, 240), (220, 255, 255)],
            [(110, 50, 150), (170, 90, 220), (220, 160, 255), (250, 230, 255)]][hue]
    glowm = Mat('#fff', emissive=True, contour=False, cols=cols)
    capm = Mat('#5a4a7a' if hue else '#3a5a6a', n=5, ambient=0.3)
    br = 0.5 + 0.5 * math.sin(i / 4 * 2 * math.pi)
    for (x, y, h, r) in sorted(((10, 28, 7, 3.2), (17, 30, 11, 4.4), (23, 27, 5, 2.6), (13, 31, 3.5, 2.0)),
                               key=lambda q: q[1]):
        s.newgroup()
        s.capsule((x, y), (x + 0.4, y - h), 0.9, 0.8, STALK)
        s.newgroup()
        s.ellipse((x + 0.4, y - h + 0.6), r, r * 0.45, Mat('#000', cols=[cols[0]], contour=False))
        s.newgroup()
        m = s.ellipse((x + 0.4, y - h), r, r * 0.75, capm, clip=s.Y < y - h + 0.6)
        s.bias[m] += 0.0
        for k in range(3):
            a = k * 2.1 + x
            s.px(x + 0.4 + math.cos(a) * r * 0.55, y - h - abs(math.sin(a)) * r * 0.4, cols[2 + (k == 0)])
        # glowing gills
        s.newgroup()
        g = s.ellipse((x + 0.4, y - h + 0.5), r * 0.8, 0.8, glowm)
        s.bias[g] += br * 0.3
    s.glow.append((17, 20, 6, cols[2]))
    return s


def crystals(i):
    s = Sprite(32, 40)
    cm = Mat('#7ab8ff', spec=0.9, shine=5, ambient=0.45, n=6)
    for (x, y, h, w, a) in ((11, 37, 12, 3.2, -0.35), (18, 38, 20, 4.2, 0.08), (24, 37, 10, 2.8, 0.45),
                            (14, 38, 7, 2.4, -0.1)):
        s.newgroup()
        tip = polar((x, y), math.pi + a, h)
        p1 = polar((x, y), math.pi / 2 + a, w)
        p2 = polar((x, y), -math.pi / 2 + a, w)
        sh1 = polar(tip, a, 3.0)
        q1 = (sh1[0] + (p1[0] - x), sh1[1] + (p1[1] - y))
        q2 = (sh1[0] + (p2[0] - x), sh1[1] + (p2[1] - y))
        s.poly([p1, q1, tip, q2, p2], cm, bevel=1.4, normal=(-0.4, -0.3, 1))
        s.newgroup()
        s.poly([(x, y), sh1, tip, q1, p1], cm, bevel=0.8, normal=(-0.8, -0.3, 0.6))
    s.px(17, 22, (255, 255, 255))
    s.glow.append((18, 26, 6, (120, 180, 255)))
    return s


def stalagmite():
    s = Sprite(32, 48)
    rm = Mat('#5a4e6a', n=6, ambient=0.25)
    s.newgroup()
    s.poly([(6, 46), (12, 30), (15, 10), (17, 4), (19, 14), (22, 30), (27, 46)], rm, bevel=5.0,
           curve=7.0, curve_axis=((16, 30), (0, 1)))
    s.newgroup()
    s.poly([(20, 46), (23, 38), (24.5, 33), (26, 38), (29, 46)], rm, bevel=2.0)
    for k in range(4):
        s.px(13 + k * 1.5, 16 + k * 7, (150, 140, 170))
    return s


def roots():
    """Roots hanging over a wall's face."""
    s = Sprite(32, 32)
    rm = Mat('#6a5240', n=5, ambient=0.3)
    r = np.random.RandomState(7)
    for k in range(5):
        s.newgroup()
        x = 3 + k * 6.5 + r.uniform(-1, 1)
        pts = [(x, 0)]
        for j in range(1, 6):
            pts.append((x + r.uniform(-1.5, 1.5), j * r.uniform(3, 5.5)))
        for a, b in zip(pts, pts[1:]):
            s.capsule(a, b, 1.2 - 0.12 * pts.index(a), 0.9 - 0.12 * pts.index(a), rm)
    return s


# ---- flooded ----------------------------------------------------------------------

WSTONE = Mat('#6e7e78', n=6, ambient=0.22, spread=0.6)
WEED = Mat('#3e7a4a', n=5, ambient=0.3)


def broken_column():
    s = Sprite(32, 48)
    s.newgroup()
    s.poly([(6, 42), (26, 42), (26, 47), (6, 47)], WSTONE, bevel=1.5)
    s.newgroup()
    s.poly([(9, 42), (9, 20), (13, 16), (16, 21), (19, 14), (23, 19), (23, 42)], WSTONE, bevel=6.0,
           curve=7.0, curve_axis=((16, 30), (0, 1)))
    for k in range(3):
        s.newgroup()
        s.line((10 + k * 6, 22), (10 + k * 6, 41), Mat('#56645e', n=4), width=0.8)
    s.newgroup()
    s.capsule((10, 35), (14, 41), 0.8, 0.6, WEED)
    s.capsule((21, 30), (22, 41), 0.8, 0.6, WEED)
    s.newgroup()
    s.poly([(20, 47), (29, 44), (31, 47)], WSTONE, bevel=1.0)
    return s


def statue():
    """A drowned angel up to her knees in moss, 32 x 56."""
    import rig
    s = Sprite(32, 56)
    sm = Mat('#7a8a84', n=6, ambient=0.25)
    s.newgroup()
    s.poly([(4, 50), (28, 50), (28, 56), (4, 56)], sm, bevel=1.5)
    b = rig.Body(rig.Pose(shN=2.6, elN=0.4, shF=2.4, elF=0.5, head=0.3), ground=50, cx=14, head_r=3.6,
                 torso=9, thigh=7, shin=7)
    s.newgroup()
    # wings behind
    s.poly([(b.neck[0] - 1, b.neck[1] + 2), (b.neck[0] - 9, b.neck[1] - 8), (b.neck[0] - 12, b.neck[1] + 2),
            (b.neck[0] - 8, b.neck[1] + 12), (b.neck[0] - 2, b.neck[1] + 8)], sm, bevel=2.0, bias=-0.06)
    s.newgroup()
    s.poly([(b.pelvis[0] - 4, b.neck[1] + 2), (b.pelvis[0] + 4.5, b.neck[1] + 2), (b.pelvis[0] + 6, 50),
            (b.pelvis[0] - 5, 50)], sm, bevel=2.4, curve=5, curve_axis=((b.pelvis[0], 40), (0, 1)))
    s.newgroup()
    s.ellipse(b.head_c, 3.4, 3.6, sm)
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.4, 1.3, sm)
    s.capsule(b.elbowN, b.handN, 1.3, 1.2, sm)
    s.newgroup()
    s.poly([(4, 50), (8, 42), (12, 46), (18, 41), (23, 45), (28, 43), (28, 50)], WEED, bevel=1.4)
    return s


def weed_wall():
    s = Sprite(32, 32)
    r = np.random.RandomState(3)
    for k in range(6):
        s.newgroup()
        x = 2 + k * 5.2
        h = r.uniform(8, 16)
        pts = [(x + math.sin(j * 1.3 + k) * 1.4, 32 - j * h / 5) for j in range(6)]
        for a, b in zip(pts, pts[1:]):
            s.capsule(a, b, 1.1, 0.8, WEED)
    return s


def shells():
    s = Sprite(32, 32)
    sh = Mat('#e8c8b0', n=4, ambient=0.4)
    for (x, y, a) in ((10, 24, 0.3), (18, 27, -0.4), (22, 21, 1.0), (14, 18, 0.0)):
        s.newgroup()
        s.ellipse((x, y), 2.4, 1.8, sh, ang=a)
        s.newgroup()
        s.line(polar((x, y), a + 1.2, 1.6), polar((x, y), a + 1.2 + math.pi, 1.6), Mat('#b09080', n=3), width=0.5)
    return s


# ---- forge -------------------------------------------------------------------------

IRON_D = Mat('#3a3c48', n=5, spec=0.5, shine=8, ambient=0.25)


def anvil():
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(10, 29), (22, 29), (20, 22), (12, 22)], WOOD_D, bevel=1.2)
    s.newgroup()
    s.poly([(13, 22), (19, 22), (18, 18), (14, 18)], IRON_D, bevel=1.0)
    s.newgroup()
    s.poly([(4, 13), (9, 15), (24, 15), (28, 13), (27, 18), (8, 18)], IRON_D, bevel=1.5, normal=(0, -0.4, 0.9))
    s.newgroup()
    s.poly([(4, 13), (8, 11), (26, 11), (28, 13), (24, 15), (9, 15)], IRON, bevel=1.2, normal=(0, -0.9, 0.5))
    s.px(18, 12, (255, 220, 180))
    return s


def brazier(i):
    s = Sprite(32, 40)
    s.newgroup()
    for (a, b) in (((10, 39), (14, 28)), ((22, 39), (18, 28)), ((16, 39), (16, 28))):
        s.capsule(a, b, 0.9, 0.9, IRON_D)
    s.newgroup()
    s.ellipse((16, 27), 8.5, 3.4, IRON, round_=0.6)
    s.newgroup()
    s.ellipse((16, 25.6), 7.2, 1.8, Mat('#000', cols=[(120, 40, 20), (200, 80, 30)], contour=False))
    flame(s, (13, 26), 7, i, seed=1)
    flame(s, (19, 26), 8.5, (i + 3) % 6, seed=2)
    flame(s, (16, 26.5), 10, (i + 1) % 6, seed=3)
    return s


def chains():
    s = Sprite(32, 32)
    cm = Mat('#5a5a66', n=4, spec=0.6, shine=8, ambient=0.3)
    for x, n in ((9, 6), (22, 4)):
        for k in range(n):
            s.newgroup()
            y = 2 + k * 4.2
            if k % 2 == 0:
                s.ellipse((x, y), 1.4, 2.4, cm, round_=0.5)
                s.erase(s.ellipse((x, y), 0.5, 1.3, cm))
            else:
                s.ellipse((x, y), 0.8, 2.4, cm)
        s.newgroup()
        s.poly([(x - 1, 2 + n * 4.2), (x + 1, 2 + n * 4.2), (x + 2.5, 5 + n * 4.2), (x, 7 + n * 4.2)],
               cm, bevel=0.6)
    return s


def barrel():
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(8, 30), (7, 18), (8, 9), (24, 9), (25, 18), (24, 30)], WOOD, bevel=6.0, curve=8.0,
           curve_axis=((16, 20), (0, 1)))
    s.newgroup()
    s.ellipse((16, 9), 8, 2.4, WOOD_D, round_=0.4, nz_boost=0.5)
    for y in (13, 25):
        s.newgroup()
        s.capsule((7.4, y), (24.6, y), 0.8, 0.8, IRON)
    return s


def crate():
    s = Sprite(32, 32)
    s.newgroup()
    s.poly([(6, 14), (26, 14), (26, 30), (6, 30)], WOOD, bevel=1.2)
    s.newgroup()
    s.poly([(5, 9), (27, 9), (26, 14), (6, 14)], WOOD_D, bevel=1.0, normal=(0, -0.8, 0.6))
    s.newgroup()
    s.line((7, 15), (25, 29), WOOD_D, width=1.6)
    s.newgroup()
    s.poly([(6, 14), (26, 14), (26, 30), (6, 30)], WOOD, bevel=0, clip=s.poly_mask([(6, 14), (26, 14), (26, 16), (6, 16)]))
    return s


# ---- shared ------------------------------------------------------------------------

def campfire(i):
    s = Sprite(48, 48)
    for (a, b) in (((10, 41), (36, 36)), ((12, 35), (38, 42)), ((18, 33), (30, 43))):
        s.newgroup()
        s.capsule(a, b, 2.0, 1.8, WOOD)
    for k in range(9):
        s.newgroup()
        a = k / 9 * 2 * math.pi
        s.ellipse((24 + math.cos(a) * 14, 40 + math.sin(a) * 5), 2.8, 2.0, STONE)
    flame(s, (20, 37), 12, i, seed=1)
    flame(s, (28, 37), 13, (i + 2) % 6, seed=2)
    flame(s, (24, 38), 17, (i + 4) % 6, seed=3)
    return s


def altar(i):
    """The Ascua on its altar: the end of the descent (32 x 56)."""
    s = Sprite(32, 56)
    s.newgroup()
    s.poly([(3, 47), (29, 47), (28, 55), (4, 55)], STONE, bevel=1.5)
    s.newgroup()
    s.poly([(7, 32), (25, 32), (24, 47), (8, 47)], STONE_L, bevel=2.0, curve=4, curve_axis=((16, 40), (0, 1)))
    s.newgroup()
    s.poly([(5, 29), (27, 29), (27, 33), (5, 33)], STONE, bevel=1.2, normal=(0, -0.6, 0.8))
    em = Mat('#fff', emissive=True, contour=False,
             cols=[(200, 60, 20), (250, 130, 40), (255, 200, 90), (255, 245, 210)])
    s.newgroup()
    b = math.sin(i / 6 * 2 * math.pi)
    s.poly([(16, 14 - b), (21, 22), (16, 28), (11, 22)], em, bevel=3.0)
    s.px(15, 19, (255, 255, 255))
    flame(s, (16, 22), 9, i, seed=5)
    return s


# ---- items (24 x 24) --------------------------------------------------------------------

GLASS = Mat('#c8d8e8', n=4, spec=0.9, shine=5, ambient=0.45)
CORK = Mat('#8a6a4a', n=3)
PAPER = Mat('#e0d4b0', n=4, ambient=0.45)
STEEL = Mat('#a8b0c0', n=5, spec=0.8, shine=6, ambient=0.35)
LEATHER = Mat('#7a5638', n=5, ambient=0.32)

POTION_COLS = ['#e04050', '#f0a030', '#50b0f0', '#70d060', '#b060e0', '#e8e0d0']


def potion(ci):
    s = Sprite(24, 24)
    liq = Mat(POTION_COLS[ci], n=5, ambient=0.45, spec=0.4)
    s.newgroup()
    s.ellipse((12, 15.5), 6.2, 6.0, GLASS)
    s.newgroup()
    s.ellipse((12, 16.5), 5.2, 4.6, liq, clip=s.Y > 13.5)
    s.newgroup()
    s.capsule((12, 9.5), (12, 6), 2.0, 2.0, GLASS)
    s.newgroup()
    s.capsule((12, 5.5), (12, 3.5), 1.8, 1.8, CORK)
    s.px(9.6, 12.5, (255, 255, 255))
    s.px(9.6, 13.5, (230, 240, 255))
    return s


def scroll(ci):
    s = Sprite(24, 24)
    seal = Mat(['#c83a2a', '#3a6ac8', '#3aa860'][ci], n=4)
    s.newgroup()
    s.poly([(5, 7), (19, 5), (20, 17), (6, 19)], PAPER, bevel=1.2, curve=4, curve_axis=((12, 12), (1, -0.1)))
    for k in range(3):
        s.newgroup()
        s.line((8, 9 + k * 3), (17, 8 + k * 3), Mat('#7a6a50', n=2), width=0.6)
    s.newgroup()
    s.capsule((4.5, 6.5), (6.5, 19.5), 1.8, 1.8, PAPER)
    s.capsule((18.5, 4.5), (20.5, 17.5), 1.8, 1.8, PAPER)
    s.newgroup()
    s.disc((14, 17), 2.4, seal)
    return s


def weapon(kind):
    s = Sprite(24, 24)
    a = -0.8   # diagonal, tip up-right
    base = (6, 19)
    D = math.pi - 0.8   # up and to the right
    if kind == 'sword':
        tip = polar(base, D, 18)
        s.newgroup()
        s.capsule(base, polar(base, D, 4), 1.0, 1.0, LEATHER)
        g = polar(base, D, 4.5)
        s.capsule(polar(g, D - math.pi / 2, 3), polar(g, D + math.pi / 2, 3), 0.9, 0.9, GOLD)
        s.newgroup()
        s.poly([polar(g, D - math.pi / 2, 1.2), tip, polar(g, D + math.pi / 2, 1.2)], STEEL, bevel=1.0)
    elif kind == 'axe':
        top = polar(base, D, 17)
        s.newgroup()
        s.capsule(base, top, 0.9, 0.9, WOOD)
        s.newgroup()
        h = polar(base, D, 13)
        s.poly([polar(h, D + math.pi / 2, 1), polar(polar(h, D + math.pi / 2, 6), D, 4),
                polar(polar(h, D + math.pi / 2, 7), D + math.pi, 2.5), polar(h, D + math.pi, 1.5)], STEEL, bevel=1.0)
    elif kind == 'mace':
        top = polar(base, D, 14)
        s.newgroup()
        s.capsule(base, top, 0.9, 0.9, WOOD)
        s.newgroup()
        s.disc(top, 3.6, STEEL)
        for k in range(6):
            s.px(*polar(top, k * 1.05, 3.8), (230, 235, 240))
    elif kind == 'daggers':
        for d in (-2.5, 2.5):
            b2 = (base[0] + d, base[1] - d * 0.4)
            s.newgroup()
            s.capsule(b2, polar(b2, D, 3), 0.8, 0.8, LEATHER)
            s.newgroup()
            s.poly([polar(polar(b2, D, 3), D - 1.57, 1.0),
                    polar(b2, D + d * 0.03, 11), polar(polar(b2, D, 3), D + 1.57, 1.0)],
                   STEEL, bevel=0.8)
    elif kind == 'staff':
        top = polar(base, D, 17)
        s.newgroup()
        s.capsule(base, top, 0.9, 0.9, WOOD)
        s.newgroup()
        s.disc(top, 2.4, Mat('#ff9a3c', emissive=True, cols=[(220, 90, 30), (255, 160, 60), (255, 230, 160)]))
    elif kind == 'hammer':
        top = polar(base, D, 15)
        s.newgroup()
        s.capsule(base, top, 0.9, 0.9, WOOD)
        s.newgroup()
        s.capsule(polar(top, D - 1.57, 4), polar(top, D + 1.57, 3), 2.4, 2.4, IRON, round_=0.5)
    return s


def armour(kind):
    s = Sprite(24, 24)
    m = {'leather': LEATHER, 'mail': Mat('#8a90a0', n=5, spec=0.5), 'plate': STEEL,
         'robe': Mat('#5a4a8a', n=5)}[kind]
    s.newgroup()
    s.poly([(5, 6), (9, 4), (12, 6), (15, 4), (19, 6), (21, 11), (18, 12), (18, 21), (6, 21), (6, 12), (3, 11)],
           m, bevel=2.0, curve=6, curve_axis=((12, 12), (0, 1)))
    if kind == 'mail':
        for y in range(8, 21, 2):
            for x in range(7 + (y // 2) % 2, 18, 2):
                s.px(x, y, (60, 64, 76))
    if kind == 'plate':
        s.newgroup()
        s.line((12, 6), (12, 20), Mat('#d8e0ea', n=3), width=0.6)
    if kind == 'robe':
        s.newgroup()
        s.line((6, 19.5), (18, 19.5), GOLD, width=1.2)
    return s


def ring(ci):
    s = Sprite(24, 24)
    gem = Mat(['#e04050', '#f0a030', '#50b0f0', '#70d060'][ci], n=5, spec=0.9, shine=5, ambient=0.45)
    s.newgroup()
    s.ellipse((12, 14), 6.0, 5.0, GOLD, round_=0.6)
    s.erase(s.ellipse((12, 14.5), 3.8, 3.0, GOLD))
    s.newgroup()
    s.disc((12, 8.5), 3.0, gem)
    s.px(11, 7.5, (255, 255, 255))
    return s


def gold_pile():
    s = Sprite(24, 24)
    for (x, y) in ((8, 18), (15, 19), (12, 16), (17, 15), (10, 13), (13, 11)):
        s.newgroup()
        s.ellipse((x, y), 3.2, 1.8, GOLD)
    return s


def ember_item(i=0):
    s = Sprite(24, 24)
    em = Mat('#fff', emissive=True, contour=False,
             cols=[(200, 60, 20), (250, 130, 40), (255, 200, 90), (255, 245, 210)])
    s.newgroup()
    s.poly([(12, 4), (17, 12), (12, 20), (7, 12)], em, bevel=2.6)
    s.px(11, 9, (255, 255, 255))
    s.glow.append((12, 12, 3, (255, 150, 60)))
    return s


# ---- the HUD's icons (32 x 32), on a dark disc in the game's style ------------------------

def icon(kind):
    s = Sprite(32, 32)
    em = lambda c: Mat('#fff', emissive=True, contour=False, cols=c)
    FIREC = [(200, 60, 20), (250, 130, 40), (255, 200, 90), (255, 245, 210)]
    ICEC = [(60, 120, 200), (110, 180, 240), (180, 230, 255), (240, 250, 255)]
    if kind == 'bash':        # a shield with a burst
        s.newgroup()
        s.ellipse((14, 16), 8, 10, Mat('#7a4a2e', n=5), round_=0.6)
        s.newgroup()
        s.disc((14, 16), 3, GOLD)
        for k in range(5):
            s.newgroup()
            a = -0.8 + k * 0.4
            s.line(polar((22, 16), a + 1.57, 3), polar((22, 16), a + 1.57, 8), em(FIREC), width=1.2)
    elif kind == 'guard':     # a tower of stone, a shield with a cross
        s.newgroup()
        s.poly([(8, 6), (24, 6), (24, 18), (16, 28), (8, 18)], Mat('#8b96aa', n=6, spec=0.5), bevel=2.0)
        s.newgroup()
        s.poly([(14.5, 9), (17.5, 9), (17.5, 23), (14.5, 23)], Mat('#a32a30', n=4), bevel=0.8)
        s.poly([(10, 13), (22, 13), (22, 16), (10, 16)], Mat('#a32a30', n=4), bevel=0.8)
    elif kind == 'vanish':    # a hood fading into smoke
        s.newgroup()
        s.poly([(16, 4), (25, 14), (24, 26), (8, 26), (7, 14)], Mat('#2c6a6e', n=5), bevel=3.0)
        s.newgroup()
        s.ellipse((16, 17), 5, 6, Mat('#000', cols=[(14, 16, 22)], contour=False))
        s.px(14, 16, (236, 240, 214))
        s.px(18, 16, (236, 240, 214))
    elif kind == 'blink':     # two footprints and a streak
        for (x, y) in ((9, 22), (21, 10)):
            s.newgroup()
            s.ellipse((x, y), 3, 4.2, Mat('#4a3630', n=4), ang=0.6)
        s.newgroup()
        s.line((11, 19), (19, 13), em([(40, 120, 130), (90, 200, 200), (200, 255, 255)]), width=1.6)
    elif kind == 'fire':
        s.newgroup()
        s.disc((18, 13), 6, em(FIREC))
        for k in range(3):
            s.newgroup()
            s.capsule((14 - k * 3, 17 + k * 3), (7 - k * 1, 24 + k * 1), 2.0 - k * 0.5, 0.6, em(FIREC))
    elif kind == 'frost':
        for k in range(6):
            s.newgroup()
            a = k * math.pi / 3
            s.line((16, 16), polar((16, 16), a, 11), em(ICEC), width=1.8)
            s.line(polar((16, 16), a, 7), polar(polar((16, 16), a, 7), a + 0.8, 3.5), em(ICEC), width=1.0)
            s.line(polar((16, 16), a, 7), polar(polar((16, 16), a, 7), a - 0.8, 3.5), em(ICEC), width=1.0)
    elif kind == 'flare':
        s.newgroup()
        s.disc((16, 16), 5, em([(255, 220, 140), (255, 250, 220), (255, 255, 255)]))
        for k in range(8):
            s.newgroup()
            a = k * math.pi / 4
            s.line(polar((16, 16), a, 7), polar((16, 16), a, 13 if k % 2 == 0 else 10),
                   em([(255, 180, 70), (255, 230, 150)]), width=1.4)
    elif kind == 'lantern':
        s.newgroup()
        s.poly([(10, 10), (22, 10), (21, 25), (11, 25)], em([(210, 120, 40), (255, 186, 80), (255, 230, 160)]), bevel=1.0)
        s.newgroup()
        s.capsule((9, 9), (23, 9), 1.4, 1.4, IRON)
        s.capsule((10, 26), (22, 26), 1.3, 1.3, IRON)
        s.capsule((16, 3), (16, 8), 1.0, 1.0, IRON)
    elif kind == 'bag':
        s.newgroup()
        s.poly([(8, 12), (24, 12), (27, 26), (5, 26)], LEATHER, bevel=4, curve=8, curve_axis=((16, 18), (0, 1)))
        s.newgroup()
        s.poly([(11, 8), (21, 8), (24, 13), (8, 13)], Mat('#5e4028', n=5), bevel=1.6)
        s.newgroup()
        s.disc((16, 15), 1.6, GOLD)
    elif kind == 'wait':      # an hourglass
        s.newgroup()
        s.poly([(9, 6), (23, 6), (17, 16), (23, 26), (9, 26), (15, 16)], GLASS, bevel=2.0)
        s.newgroup()
        s.poly([(12, 21), (20, 21), (21, 25), (11, 25)], Mat('#e0c080', n=4), bevel=1)
        s.newgroup()
        s.capsule((7, 5), (25, 5), 1.4, 1.4, WOOD)
        s.capsule((7, 27), (25, 27), 1.4, 1.4, WOOD)
    elif kind == 'potion':
        return potion(0)
    elif kind == 'stairs':
        for k in range(4):
            s.newgroup()
            s.rect(6 + k * 4, 8 + k * 5, 20 - k * 4, 4, STONE_L, bevel=1.0, bias=-k * 0.1)
    elif kind == 'pickup':
        s.newgroup()
        s.poly([(10, 4), (14, 4), (14, 14), (18, 10), (21, 13), (12, 24), (5, 16), (8, 13), (10, 15)],
               props.BONE, bevel=1.6)
    return s


# ---- the logo ------------------------------------------------------------------------------

# Strokes of each letter of the name, in a 10 x 14 box: lines (x0, y0, x1, y1).
LETTERS = {
    'L': [(2, 1, 2, 13), (2, 13, 9, 13)],
    'U': [(2, 1, 2, 10), (8, 1, 8, 10), (2, 10, 5, 13), (5, 13, 8, 10)],
    'M': [(1.5, 13, 1.5, 1), (1.5, 1, 5, 8), (5, 8, 8.5, 1), (8.5, 1, 8.5, 13)],
    'B': [(2, 1, 2, 13), (2, 1, 6.5, 1), (6.5, 1, 8, 3.5), (8, 3.5, 6.5, 6.5), (2, 6.5, 6.5, 6.5),
          (6.5, 6.5, 8.5, 9.5), (8.5, 9.5, 7, 13), (7, 13, 2, 13)],
    'R': [(2, 1, 2, 13), (2, 1, 6.5, 1), (6.5, 1, 8, 3.5), (8, 3.5, 6.5, 6.5), (2, 6.5, 6.5, 6.5),
          (5, 6.5, 8.5, 13)],
    'E': [(2, 1, 2, 13), (2, 1, 8.5, 1), (2, 6.8, 7, 6.8), (2, 13, 8.5, 13)],
}


def logo(i=0, word='LUMBRE'):
    """The title: the name in hammered brass, an ember burning over the U."""
    sc = 2.4
    w = int(len(word) * 11 * sc + 16)
    s = Sprite(w, int(16 * sc + 26))
    brass = Mat('#c27a2a', n=7, spec=0.45, shine=7, ambient=0.22, spread=0.7)
    for k, ch in enumerate(word):
        ox = 8 + k * 11 * sc
        for (x0, y0, x1, y1) in LETTERS[ch]:
            s.newgroup()
            s.capsule((ox + x0 * sc, 22 + y0 * sc), (ox + x1 * sc, 22 + y1 * sc), 1.9 * sc * 0.62, 1.9 * sc * 0.62,
                      brass, grp=k)
    ux = 8 + 1 * 11 * sc + 5 * sc
    flame(s, (ux, 22 + 9 * sc), 15, i, seed=4)
    return s


if __name__ == '__main__':
    import sys
    out = sys.argv[1] if len(sys.argv) > 1 else '/tmp/p2.png'
    fr = [shrooms(0, 0).render(), shrooms(0, 1).render(), crystals(0).render()[:32], stalagmite().render()[:32],
          roots().render(), broken_column().render()[:32], weed_wall().render(), shells().render(),
          anvil().render(), brazier(0).render()[:32], chains().render(), barrel().render(), crate().render()]
    px.sheet(fr, cols=13, scale=3, bg=(60, 56, 70, 255)).save(out)
    it = [potion(c).render() for c in range(6)] + [scroll(c).render() for c in range(3)] + \
         [weapon(k).render() for k in ('sword', 'axe', 'mace', 'daggers', 'staff', 'hammer')] + \
         [armour(k).render() for k in ('leather', 'mail', 'plate', 'robe')] + \
         [ring(c).render() for c in range(4)] + [gold_pile().render(), ember_item().render()]
    px.sheet(it, cols=12, scale=4, bg=(40, 36, 50, 255)).save(out.replace('.png', '_items.png'))
    ic = [icon(k).render() for k in ('bash', 'guard', 'vanish', 'blink', 'fire', 'frost', 'flare', 'lantern',
                                     'bag', 'wait', 'stairs', 'pickup')]
    px.sheet(ic, cols=12, scale=4, bg=(40, 36, 50, 255)).save(out.replace('.png', '_icons.png'))
    px.sheet([logo(0).render()], scale=3, bg=(20, 16, 24, 255)).save(out.replace('.png', '_logo.png'))
    px.sheet([campfire(0).render(), altar(0).render()[:48], statue().render()[:48]], scale=3,
             bg=(60, 56, 70, 255)).save(out.replace('.png', '_misc.png'))
