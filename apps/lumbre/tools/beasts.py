"""The rest of the bestiary: one function per monster, fn(i, mode) -> Sprite.

mode is 'idle', 'move', 'attack' or 'hurt'; i the frame. Death is not
drawn: the engine dissolves the hurt frame into embers.

Crypt:    rat, skeleton and wraith (monsters.py), bat
Caves:    spitcap (a mushroom that spits), slug, beetle
Flooded:  drowned, eel, toad
Forge:    imp, automaton, slag
"""
import math

import numpy as np

import px
from px import Mat, Sprite, polar, lerp
import rig
import monsters

K = 1.2
W, H = 56, 56


def _t(i, n):
    return i / n * 2 * math.pi


# ---- the bat ------------------------------------------------------------------

BATSKIN = Mat('#4a3448', n=5, ambient=0.28)
WING = Mat('#5e3a52', n=5, ambient=0.3)
WING_IN = Mat('#7a4a5a', n=4, ambient=0.3)


def bat(i, mode='idle'):
    s = Sprite(W, H, K)
    t = _t(i, 4)
    flap = math.sin(t)
    cx = 22 + ({1: -1, 2: 4, 3: 2}.get(i, 0) if mode == 'attack' else 0)
    cy = 24 + math.cos(t) * 1.5
    # far wing
    s.newgroup()
    wy = cy - 1 - flap * 7
    s.poly([(cx - 1, cy - 1), (cx - 6, wy - 2), (cx - 12, wy + 2), (cx - 10, cy + 2 - flap * 2),
            (cx - 6, cy + 1)], WING, bevel=1.2, bias=-0.12)
    s.newgroup()
    s.ellipse((cx, cy), 3.6, 4.2, BATSKIN)
    s.newgroup()
    s.ellipse((cx + 3.2, cy - 2.2), 2.6, 2.4, BATSKIN)
    s.poly([(cx + 2.0, cy - 4.0), (cx + 2.6, cy - 7.4), (cx + 3.8, cy - 4.4)], BATSKIN, bevel=0.6)
    s.poly([(cx + 3.6, cy - 4.0), (cx + 4.8, cy - 7.0), (cx + 5.0, cy - 3.8)], BATSKIN, bevel=0.6)
    s.px(cx + 4.2, cy - 2.4, (255, 220, 80))
    if mode == 'attack' and i == 2:
        s.px(cx + 5.0, cy - 0.8, (240, 240, 230))
    # near wing
    s.newgroup()
    wy = cy - flap * 8
    pts = [(cx - 1, cy - 1), (cx + 3, wy - 3), (cx + 9, wy - 1), (cx + 13, wy + 3),
           (cx + 10, cy + 3 - flap * 3), (cx + 7, cy + 1.5 - flap * 2), (cx + 4, cy + 3 - flap * 2),
           (cx + 1, cy + 2)]
    s.poly(pts, WING, bevel=1.4)
    s.newgroup()
    s.line((cx, cy), (cx + 9, wy - 1), WING_IN, width=0.7)
    s.line((cx, cy), (cx + 12, wy + 3), WING_IN, width=0.6)
    # the bat flies: a shadow is drawn by the engine, the sprite floats
    return s


# ---- the spitcap -----------------------------------------------------------------

CAP = Mat('#7a3a8a', n=6, ambient=0.3)
CAP_SPOT = Mat('#e6d2f0', n=3, ambient=0.5)
STALK = Mat('#cfc2a8', n=5, ambient=0.32)
GILL = Mat('#5a2a5a', n=3, ambient=0.3)
GLOWCAP = Mat('#9aff7a', emissive=True, contour=False,
              cols=[(60, 160, 90), (110, 230, 120), (190, 255, 170), (240, 255, 220)])


def spitcap(i, mode='idle'):
    """A mushroom as tall as a man, rooted; its cap puffs and it spits."""
    s = Sprite(W, H, K)
    t = _t(i, 4)
    puff = math.sin(t) * 0.5 + 0.5
    if mode == 'attack':
        puff = [0.2, 1.0, 1.4, 0.6][i % 4]
    if mode == 'hurt':
        puff = -0.3
    gy = 44
    cx = 21
    # roots
    s.newgroup()
    for a in (-0.9, -0.3, 0.5, 1.0):
        s.capsule((cx, gy - 2), polar((cx, gy - 1), a + math.pi / 2 * (1 if a > 0 else -1) * 0.8, 6),
                  1.0, 0.5, STALK, bias=-0.15)
    s.newgroup()
    s.capsule((cx, gy - 1), (cx + 0.5, gy - 14), 3.4, 2.6, STALK)
    # a ring on the stalk
    s.newgroup()
    s.ellipse((cx + 0.4, gy - 10.5), 3.8, 1.2, STALK, bias=0.05)
    s.newgroup()
    cy = gy - 17 - puff * 0.6
    rx = 10 + puff * 1.2
    s.ellipse((cx + 0.6, cy + 2.2), rx * 0.92, 2.4, GILL)
    s.newgroup()
    s.ellipse((cx + 0.6, cy), rx, 6.8 + puff * 0.6, CAP, clip=s.Y < (cy + 2.4) * 1.0)
    # spots, glowing at the edge
    for (dx, dy, r) in ((-5, -2, 1.4), (1, -4.5, 1.6), (5.5, -1.5, 1.2), (-1.5, 0.5, 1.0), (8, 0.8, 0.9)):
        s.newgroup()
        s.disc((cx + 0.6 + dx, cy + dy), r, CAP_SPOT, nz_boost=0.5)
    # the mouth: a slit under the cap that opens to spit
    open_ = mode == 'attack' and i in (1, 2)
    s.newgroup()
    s.ellipse((cx + 3.0, gy - 12.5), 1.6, 0.6 + (1.0 if open_ else 0), Mat('#000', cols=[(30, 14, 30)], contour=False))
    s.px(cx + 2.0, gy - 14.5, (255, 240, 120))
    s.px(cx + 4.2, gy - 14.5, (255, 240, 120))
    if open_:
        s.newgroup()
        s.disc((cx + 7 + i * 2, gy - 12.5), 1.6 + i * 0.4, GLOWCAP)
    s.glow.append((cx + 0.6, cy, 5, (150, 120, 255)))
    return s


# ---- the slug -----------------------------------------------------------------------

SLIME = Mat('#7fa04a', n=6, spec=0.6, shine=6, ambient=0.3)
SLIME_D = Mat('#5a7a3a', n=5, spec=0.4, shine=6, ambient=0.3)


def slug(i, mode='idle'):
    s = Sprite(W, H, K)
    t = _t(i, 4)
    gy = 44
    stretch = math.sin(t) * 1.5 if mode == 'move' else math.sin(t) * 0.4
    lunge = {1: -1.5, 2: 3, 3: 1.5}.get(i, 0) if mode == 'attack' else 0
    cx = 20 + lunge
    s.newgroup()
    # body: a long low hump, the head raised
    s.ellipse((cx - 2, gy - 3.2), 10 + stretch, 3.6, SLIME_D)
    s.newgroup()
    s.ellipse((cx - 1, gy - 5.2), 8.5 + stretch * 0.6, 4.4, SLIME)
    s.newgroup()
    hx = cx + 8 + stretch
    s.ellipse((hx, gy - 7.5), 3.6, 4.2, SLIME, ang=0.3)
    # eye stalks
    s.newgroup()
    sway = math.sin(t * 2) * 0.8
    for d, ln in ((-0.25, 6.5), (0.35, 5.5)):
        e = polar((hx + 0.5, gy - 10), math.pi + d + sway * 0.1, ln)
        s.capsule((hx + 0.5, gy - 10), e, 0.7, 0.6, SLIME)
        s.disc(e, 1.2, SLIME)
        s.px(e[0] + 0.3, e[1], (30, 20, 20))
    # spots along the back
    for k in range(4):
        s.px(cx - 6 + k * 3.5, gy - 8.0 + abs(k - 1.5) * 0.5, (210, 230, 120))
    if mode == 'attack' and i == 2:
        s.newgroup()
        s.ellipse((hx + 4, gy - 6), 1.8, 1.2, Mat('#c8ff70', emissive=True, cols=[(160, 220, 80), (210, 255, 140)]))
    return s


# ---- the beetle ----------------------------------------------------------------------

SHELL = Mat('#2a4a6a', n=6, spec=0.9, shine=7, ambient=0.25)
CHITIN = Mat('#26202e', n=5, spec=0.5, shine=8, ambient=0.25)
HORN = Mat('#c8b48a', n=4, spec=0.5, ambient=0.3)


def beetle(i, mode='idle'):
    """A beetle the size of a calf, armoured; it charges in straight lines."""
    s = Sprite(W, H, K)
    t = _t(i, 4)
    gy = 44
    run = mode == 'move' or (mode == 'attack' and i in (1, 2))
    lunge = {1: -1.5, 2: 4, 3: 2}.get(i, 0) if mode == 'attack' else 0
    cx = 20 + lunge
    bob = math.sin(t * 2) * 0.4 if run else 0
    # far legs
    for k in range(3):
        s.newgroup()
        ph = t * 2 + k * 2.1
        sw = math.sin(ph) * (2.0 if run else 0.3)
        x = cx - 6 + k * 5.5
        s.capsule((x, gy - 5), (x + 2 + sw, gy - 2.5), 0.8, 0.6, CHITIN, bias=-0.15)
        s.capsule((x + 2 + sw, gy - 2.5), (x + 1 + sw, gy), 0.6, 0.5, CHITIN, bias=-0.15)
    s.newgroup()
    s.ellipse((cx + 8.5, gy - 6 + bob), 3.4, 3.0, CHITIN)
    # horn
    s.newgroup()
    s.poly([(cx + 10, gy - 7 + bob), (cx + 15, gy - 13 + bob), (cx + 14.5, gy - 8.5 + bob),
            (cx + 12, gy - 4.5 + bob)], HORN, bevel=0.8)
    s.newgroup()
    s.ellipse((cx, gy - 8 + bob), 9.5, 6.6, SHELL, clip=s.Y < (gy - 4 + bob))
    s.newgroup()
    s.line((cx - 8, gy - 8.5 + bob), (cx + 8.5, gy - 9 + bob), CHITIN, width=0.6)
    for k in range(3):
        s.px(cx - 3 + k * 3.5, gy - 12.0 + bob + abs(k - 1) * 0.7, (190, 230, 255))
    s.px(cx + 10.0, gy - 6.6 + bob, (255, 120, 60))
    # near legs
    for k in range(3):
        s.newgroup()
        ph = t * 2 + k * 2.1 + math.pi
        sw = math.sin(ph) * (2.2 if run else 0.3)
        x = cx - 5 + k * 5.5
        s.capsule((x, gy - 4.5), (x + 2 + sw, gy - 2), 0.9, 0.7, CHITIN)
        s.capsule((x + 2 + sw, gy - 2), (x + 1 + sw, gy + 0.3), 0.7, 0.5, CHITIN)
    return s


# ---- the drowned ------------------------------------------------------------------------

DFLESH = Mat('#6e8a7e', n=5, ambient=0.3)
DFLESH_D = Mat('#516a62', n=5, ambient=0.28)
RAGS = Mat('#3e4a52', n=5, ambient=0.28)
KELP = Mat('#3e6a3a', n=4, ambient=0.3)


def drowned(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose.copy(lean=pose.lean + 0.18, head=pose.head + 0.25), head_r=4.2, torso=8.6)
    p = pose
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.6, 1.4, DFLESH_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 1.4, 1.2, DFLESH_D, bias=-0.1)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 1.9, 1.6, RAGS, bias=-0.14)
    s.capsule(b.kneeF, b.footF, 1.6, 1.4, DFLESH_D, bias=-0.14)
    s.newgroup()
    s.capsule(b.pelvis, lerp(b.pelvis, b.neck, 0.88), 3.6, 4.2, DFLESH)
    # rags hanging, dripping
    s.newgroup()
    px_, py_ = b.pelvis
    s.poly([(px_ - 4, py_ - 6), (px_ + 4.5, py_ - 5), (px_ + 4, py_ + 4), (px_ + 2, py_ + 2.5),
            (px_ + 0.5, py_ + 5.5), (px_ - 1.5, py_ + 3), (px_ - 3.5, py_ + 5)], RAGS, bevel=1.2)
    # kelp over a shoulder
    s.newgroup()
    s.capsule((b.neck[0] - 2, b.neck[1] + 1), (px_ - 3, py_ + 2 + p.cape), 0.9, 0.6, KELP)
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 2.0, 1.7, RAGS)
    s.capsule(b.kneeN, b.footN, 1.7, 1.5, DFLESH)
    s.ellipse((b.footN[0] + 1, b.footN[1]), 2.0, 1.0, DFLESH)
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx, hy), b.head_r, b.head_r * 1.05, DFLESH)
    # lank hair over the face
    s.newgroup()
    s.poly([(hx - 4, hy - 1), (hx - 1, hy - 4.6), (hx + 3.6, hy - 3), (hx + 3.0, hy + 1),
            (hx + 1.8, hy - 1), (hx + 0.5, hy + 4.5), (hx - 1, hy + 1), (hx - 3.5, hy + 5)],
           Mat('#1e2a2a', n=4, ambient=0.3), bevel=1.0)
    s.px(hx + 2.8, hy + 0.2, (220, 255, 230))
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.6, 1.4, DFLESH)
    s.capsule(b.elbowN, b.handN, 1.4, 1.3, DFLESH)
    for k in (-0.5, 0, 0.5):
        s.capsule(b.handN, polar(b.handN, b.fore_angN + k, 2.4), 0.45, 0.35, DFLESH)
    return s


# ---- the eel --------------------------------------------------------------------------------

EEL = Mat('#3a5a6a', n=6, spec=0.6, shine=8, ambient=0.28)
EEL_B = Mat('#c8c090', n=4, ambient=0.35)


def eel(i, mode='idle'):
    """An eel risen out of the water: only its front half shows. The
    engine draws it on a water cell, cut at the waterline."""
    s = Sprite(W, H, K)
    t = _t(i, 4)
    rise = {'idle': 0.0, 'move': 0.0, 'attack': [0.3, 0.8, 1.2, 0.6][i % 4], 'hurt': -0.2}[mode]
    gy = 44
    base = (21, gy + 1)
    pts = []
    n = 8
    for k in range(n):
        u = k / (n - 1)
        x = base[0] + math.sin(t + u * 3) * 2.2 * (1 - u) + u * (4 + rise * 6)
        y = base[1] - u * (16 + rise * 4)
        pts.append((x, y))
    for k in range(n - 1):
        s.newgroup()
        r0 = 3.4 - k * 0.2
        s.capsule(pts[k], pts[k + 1], r0, r0 - 0.2, EEL)
    hx, hy = pts[-1]
    s.newgroup()
    s.ellipse((hx + 2.5, hy), 4.2, 2.8, EEL, ang=0.2 - rise * 0.3)
    s.newgroup()
    jaw = rise > 0.5
    s.ellipse((hx + 3.0, hy + 2.0 + (1.2 if jaw else 0)), 3.0, 1.2, EEL_B, ang=0.3)
    s.px(hx + 3.5, hy - 1, (255, 230, 90))
    # a fin down the back
    s.newgroup()
    fin = [(pts[k][0] - 2.8, pts[k][1]) for k in range(2, n)]
    s.poly(fin + [(p[0] - 1, p[1]) for p in reversed(fin)], Mat('#6a8aa0', n=4), bevel=0.5)
    return s


# ---- the toad ---------------------------------------------------------------------------------

TOAD = Mat('#6a7a3a', n=6, ambient=0.28)
TOAD_B = Mat('#d0c080', n=4, ambient=0.35)
WART = Mat('#8a6a3a', n=3)


def toad(i, mode='idle'):
    s = Sprite(W, H, K)
    t = _t(i, 4)
    gy = 44
    hop = 0.0
    if mode == 'move':
        hop = [0, 4, 6, 2][i % 4]
    throat = (math.sin(t) * 0.5 + 0.5) if mode == 'idle' else 0
    cx = 20
    cy = gy - 6 - hop
    # back leg
    s.newgroup()
    stretch = hop * 0.6
    s.ellipse((cx - 6, cy + 2 + stretch * 0.3), 4.0, 3.2 + stretch * 0.4, TOAD, bias=-0.05)
    s.ellipse((cx - 4 - stretch, gy - 1 + (0 if hop < 1 else -hop + 2)), 3.4, 1.2, TOAD)
    s.newgroup()
    s.ellipse((cx, cy), 8.5, 6.0, TOAD)
    s.newgroup()
    s.ellipse((cx + 3, cy + 3.2 + throat), 4.5 + throat, 2.2 + throat * 1.2, TOAD_B)
    # warts
    for (dx, dy) in ((-4, -3), (-1, -5), (2, -4), (-6, -1)):
        s.newgroup()
        s.disc((cx + dx, cy + dy), 0.9, WART, nz_boost=0.4)
    # head and eyes
    s.newgroup()
    s.ellipse((cx + 5.5, cy - 3.5), 2.4, 2.4, TOAD)
    s.disc((cx + 6.2, cy - 4.2), 1.4, Mat('#e8c040', n=3))
    s.px(cx + 6.6, cy - 4.2, (20, 14, 10))
    # front leg
    s.newgroup()
    s.capsule((cx + 4, cy + 3), (cx + 6, gy - 0.6), 1.3, 1.0, TOAD)
    if mode == 'attack' and i in (1, 2):
        s.newgroup()
        ln = 6 + i * 5
        s.capsule((cx + 8, cy - 1), (cx + 8 + ln, cy - 1.5), 0.8, 0.8, Mat('#d06070', n=4))
        s.disc((cx + 8 + ln, cy - 1.5), 1.5, Mat('#d06070', n=4))
    return s


# ---- the imp ---------------------------------------------------------------------------------------

IMPSKIN = Mat('#b8442e', n=6, ambient=0.3)
IMPSKIN_D = Mat('#8a2e26', n=5, ambient=0.28)
IMPWING = Mat('#4a2228', n=4, ambient=0.3)
FIRE = Mat('#ffa040', emissive=True, contour=False,
           cols=[(200, 60, 20), (250, 130, 40), (255, 200, 90), (255, 250, 210)])


def imp(pose, i=0, firing=False):
    """A small horned imp on bat wings that keeps away and throws fire."""
    s = Sprite(W, H, K)
    b = rig.Body(pose.copy(bob=pose.bob - 4), head_r=3.8, torso=6.0, thigh=4.4, shin=4.2,
                 upper=3.8, fore=3.4)
    t = _t(i, 4)
    flap = math.sin(t * 2)
    # wings behind
    s.newgroup()
    n = b.neck
    for side, bias in ((-1, -0.12), (1, 0)):
        wy = n[1] - 3 - flap * 4
        s.poly([(n[0] - 1, n[1] + 2), (n[0] - 6 - side, wy), (n[0] - 11, wy + 3), (n[0] - 8, n[1] + 4),
                (n[0] - 5, n[1] + 6)], IMPWING, bevel=1.0, bias=bias)
    # tail
    s.newgroup()
    px_, py_ = b.pelvis
    s.capsule((px_ - 1, py_), (px_ - 6, py_ + 3 + math.sin(t) * 1.5), 0.7, 0.5, IMPSKIN_D)
    s.poly([(px_ - 6, py_ + 1.6), (px_ - 8.5, py_ + 3.5), (px_ - 6, py_ + 5)], IMPSKIN_D, bevel=0.5)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 1.2, 1.0, IMPSKIN_D, bias=-0.12)
    s.capsule(b.kneeF, b.footF, 1.0, 0.8, IMPSKIN_D, bias=-0.12)
    s.newgroup()
    s.capsule(b.pelvis, lerp(b.pelvis, b.neck, 0.9), 2.6, 3.0, IMPSKIN)
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 1.3, 1.1, IMPSKIN)
    s.capsule(b.kneeN, b.footN, 1.1, 0.9, IMPSKIN)
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx, hy), b.head_r, b.head_r, IMPSKIN)
    s.newgroup()
    s.poly([(hx - 1, hy - 3), (hx - 3.5, hy - 7), (hx + 0.5, hy - 3.5)], HORN, bevel=0.6)
    s.poly([(hx + 1.5, hy - 3.2), (hx + 2.0, hy - 7.5), (hx + 3.2, hy - 2.6)], HORN, bevel=0.6)
    s.px(hx + 2.2, hy - 0.2, (255, 240, 120))
    s.px(hx + 2.4, hy + 1.8, (60, 10, 10))
    s.px(hx + 1.6, hy + 1.8, (240, 230, 220))
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.1, 1.0, IMPSKIN)
    s.capsule(b.elbowN, b.handN, 1.0, 0.9, IMPSKIN)
    s.newgroup()
    fr = 1.6 + (1.6 if firing else 0.4) + math.sin(t * 3) * 0.3
    s.disc(polar(b.handN, b.fore_angN, 1.6), fr, FIRE)
    s.glow.append((b.handN[0], b.handN[1], 2, (255, 150, 60)))
    return s


# ---- the automaton -------------------------------------------------------------------------------

BRONZE = Mat('#9a6a3a', n=6, spec=0.7, shine=7, ambient=0.25)
BRONZE_D = Mat('#6e4a2a', n=6, spec=0.5, shine=7, ambient=0.24)
CORE = Mat('#ffb050', emissive=True, contour=False,
           cols=[(220, 90, 30), (255, 160, 60), (255, 220, 140), (255, 250, 230)])


def automaton(pose):
    """A bronze forge-guard, broad and slow, a furnace in its chest."""
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=3.6, torso=9.0, thigh=5.6, shin=5.8, upper=5.4, fore=5.2)
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 2.0, 1.9, BRONZE_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 2.2, 2.4, BRONZE_D, bias=-0.1)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 2.4, 2.2, BRONZE_D, bias=-0.12)
    s.capsule(b.kneeF, b.footF, 2.4, 2.2, BRONZE_D, bias=-0.12)
    s.newgroup()
    top = lerp(b.pelvis, b.neck, 0.95)
    s.capsule(b.pelvis, top, 4.0, 5.6, BRONZE)
    # the furnace grille
    s.newgroup()
    c = lerp(b.pelvis, b.neck, 0.6)
    s.ellipse((c[0] + 2.0, c[1]), 2.4, 2.6, CORE)
    for k in range(3):
        s.newgroup()
        s.line((c[0] + 0.2, c[1] - 1.6 + k * 1.6), (c[0] + 4.0, c[1] - 1.6 + k * 1.6), BRONZE_D, width=0.6)
    s.glow.append((c[0] + 2, c[1], 3, (255, 160, 60)))
    # rivets
    for k in range(4):
        s.px(c[0] - 3 + k * 0.4, c[1] - 4 + k * 2.4, (240, 210, 150))
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 2.6, 2.3, BRONZE)
    s.disc(b.kneeN, 2.0, BRONZE, bias=0.06)
    s.capsule(b.kneeN, b.footN, 2.5, 2.3, BRONZE)
    s.ellipse((b.footN[0] + 1.2, b.footN[1]), 3.0, 1.4, BRONZE_D)
    s.newgroup()
    hx, hy = b.head_c
    s.poly([(hx - 3, hy - 3), (hx + 3.6, hy - 3.4), (hx + 3.8, hy + 2.8), (hx - 2.8, hy + 3)], BRONZE, bevel=1.4)
    s.newgroup()
    s.rect(hx + 0.6, hy - 0.8, 3.0, 1.2, CORE, bevel=0)
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 2.2, 2.0, BRONZE)
    s.ellipse((b.shN[0], b.shN[1] + 0.5), 3.4, 2.8, BRONZE, bias=0.05)
    s.newgroup()
    s.capsule(b.elbowN, b.handN, 2.3, 2.8, BRONZE)
    s.disc(polar(b.handN, b.fore_angN, 1.5), 2.6, BRONZE_D)
    return s


# ---- the slag --------------------------------------------------------------------------------------

SLAG = Mat('#3a3036', n=5, ambient=0.25)
SLAGHOT = Mat('#ff7a30', emissive=True, contour=False,
              cols=[(170, 40, 20), (230, 90, 30), (255, 160, 60), (255, 220, 140)])


def slag(i, mode='idle', small=False):
    """A crawling lump of cooling slag with molten cracks; it splits."""
    s = Sprite(W, H, K)
    t = _t(i, 4)
    gy = 44
    sc = 0.65 if small else 1.0
    squash = math.sin(t) * 0.12
    if mode == 'move':
        squash = math.sin(t * 2) * 0.25
    lunge = {1: -1, 2: 3, 3: 1.5}.get(i, 0) if mode == 'attack' else 0
    cx = 21 + lunge
    rx = 9 * sc * (1 + squash)
    ry = 7 * sc * (1 - squash)
    s.newgroup()
    s.ellipse((cx, gy - ry + 0.5), rx, ry, SLAG)
    for k in range(4):
        s.newgroup()
        a = k * 1.7 + 0.4
        x = cx + math.cos(a) * rx * 0.4
        y = gy - ry + math.sin(a) * ry * 0.4
        s.capsule((x, y), (x + math.cos(a + 1) * rx * 0.5, y + math.sin(a + 1) * ry * 0.4), 0.7, 0.4, SLAGHOT)
    s.newgroup()
    s.ellipse((cx + rx * 0.45, gy - ry * 1.3), 1.6 * sc, 1.2 * sc, SLAGHOT)
    s.px(cx + rx * 0.55, gy - ry * 1.35, (255, 255, 220))
    s.glow.append((cx, gy - ry, 3, (255, 120, 40)))
    return s


def anims_pose(fn, n_idle=4):
    return {
        'idle': [fn(rig.idle(i, n_idle)) for i in range(n_idle)],
        'move': [fn(rig.walk(i)) for i in range(6)],
        'attack': [fn(rig.attack(i)) for i in range(5)],
        'hurt': [fn(rig.hurt(0))],
    }


def anims_mode(fn, n_idle=4, n_move=4):
    return {
        'idle': [fn(i, 'idle') for i in range(n_idle)],
        'move': [fn(i, 'move') for i in range(n_move)],
        'attack': [fn(i, 'attack') for i in range(4)],
        'hurt': [fn(0, 'hurt')],
    }


def imp_anims():
    return {
        'idle': [imp(rig.idle(i, 4), i) for i in range(4)],
        'move': [imp(rig.walk(i), i % 4) for i in range(4)],
        'attack': [imp(rig.cast(i), i, firing=i in (1, 2)) for i in range(4)],
        'hurt': [imp(rig.hurt(0), 0)],
    }


def slow_walk(i, n=6):
    p = rig.walk(i, n)
    return p.copy(hipN=p.hipN * 0.6, hipF=p.hipF * 0.6, shN=p.shN * 0.5 + 0.2, shF=p.shF * 0.5)


BESTIARY = {
    'rat': lambda: monsters.anims_beast(monsters.rat),
    'skeleton': lambda: {k: v for k, v in monsters.anims_humanoid(monsters.skeleton).items() if k != 'death'},
    'wraith': lambda: monsters.anims_beast(monsters.wraith, 6, 6),
    'bat': lambda: anims_mode(bat, 4, 4),
    'spitcap': lambda: anims_mode(spitcap, 4, 4),
    'slug': lambda: anims_mode(slug, 4, 4),
    'beetle': lambda: anims_mode(beetle, 4, 4),
    'drowned': lambda: {
        'idle': [drowned(rig.idle(i, 4)) for i in range(4)],
        'move': [drowned(slow_walk(i)) for i in range(6)],
        'attack': [drowned(rig.attack(i).copy(shF=rig.attack(i).shN)) for i in range(5)],
        'hurt': [drowned(rig.hurt(0))]},
    'eel': lambda: anims_mode(eel, 4, 4),
    'toad': lambda: anims_mode(toad, 4, 4),
    'imp': imp_anims,
    'automaton': lambda: {
        'idle': [automaton(rig.idle(i, 4)) for i in range(4)],
        'move': [automaton(slow_walk(i)) for i in range(6)],
        'attack': [automaton(rig.attack(i)) for i in range(5)],
        'hurt': [automaton(rig.hurt(0))]},
    'slag': lambda: anims_mode(slag, 4, 4),
    'slagling': lambda: anims_mode(lambda i, m: slag(i, m, True), 4, 4),
}


if __name__ == '__main__':
    import sys
    from PIL import Image
    names = list(BESTIARY)
    rows = []
    for n in names:
        a = BESTIARY[n]()
        rows.append((a['idle'][:2] + a['move'][:2] + a['attack'][1:3] + a['hurt'])[:7])
    im = Image.new('RGBA', (W * 7, H * len(rows)), (34, 30, 44, 255))
    for r, row in enumerate(rows):
        for c, f in enumerate(row):
            im.alpha_composite(px.to_image(f.render()), (c * W, r * H))
    im.resize((im.width * 3, im.height * 3), Image.NEAREST).save(sys.argv[1] if len(sys.argv) > 1 else '/tmp/b.png')
