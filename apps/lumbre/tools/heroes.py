"""The four heroes, drawn with px.py on the rig of rig.py.

Each class has a silhouette of its own so it reads at a glance in the dark:

- the Guardian: plate, a crimson tabard with the ember, a round shield on
  the far arm, a red plume; broad and square.
- the Shade: a hooded teal cloak with a pointed hood, a scarf over the face,
  two curved knives; lean, low, cloak tails.
- the Ash witch: a long violet robe with gold hems, a tall hat with a bent
  tip, white hair, a staff whose ember crystal is a light of its own.
- the Lamplighter: a wide-brimmed hat, a long ochre coat, a lantern on a
  pole (the biggest light in the game) and a hook-hammer.
"""
import math

import px
from px import Mat, Sprite, polar, lerp
import rig

K = 1.2            # design units are 1/K pixel: the figures are drawn 20 % bigger
W, H = 56, 56

# shared materials
SKIN = Mat('#e2ad8a', ambient=0.45, cols=[(112, 62, 66), (172, 104, 88), (222, 160, 126), (246, 204, 170)])
SKIN_D = Mat('#a8684e', n=4, ambient=0.42)
EYE = (24, 16, 30)


def eye(s, b, col=EYE, glow=None):
    hx, hy = b.head_c
    ex, ey = hx + b.head_r * 0.45, hy + 0.2
    s.px(ex, ey, glow or col)


# ---- the Guardian ----------------------------------------------------------

STEEL = Mat('#7a8499', n=6, spec=0.5, shine=9, ambient=0.18, spread=0.7)
STEEL_D = Mat('#5c647a', n=6, spec=0.35, shine=9, ambient=0.16, spread=0.7)
BRASS = Mat('#c99a3e', n=5, spec=0.65, shine=8, ambient=0.3)
CRIMSON = Mat('#a32a30', n=5, ambient=0.3)
CRIMSON_D = Mat('#7a1f2c', n=5, ambient=0.3)
LEATHER = Mat('#6e4a33', n=4, ambient=0.32)
PLUME = Mat('#d63a2e', n=4, ambient=0.35)
SHIELD = Mat('#5a3424', n=5, ambient=0.3)
BLADE = Mat('#b9c3cf', n=5, spec=0.9, shine=6, ambient=0.35)


def sword(s, hand, ang, length=12, m=BLADE):
    tip = polar(hand, ang, length)
    base = polar(hand, ang, 1.5)
    pommel = polar(hand, ang + math.pi, 2.2)
    g = s.newgroup()
    s.capsule(pommel, hand, 1.0, 0.9, LEATHER)
    s.disc(pommel, 1.1, BRASS)
    # cross guard perpendicular to the blade
    gx = polar(base, ang + math.pi / 2, 2.6)
    gy = polar(base, ang - math.pi / 2, 2.6)
    s.capsule(gx, gy, 0.8, 0.8, BRASS)
    s.newgroup()
    p1 = polar(base, ang + math.pi / 2, 1.1)
    p2 = polar(base, ang - math.pi / 2, 1.1)
    t1 = polar(tip, ang + math.pi, 2.0)
    q1 = polar(t1, ang + math.pi / 2, 1.0)
    q2 = polar(t1, ang - math.pi / 2, 1.0)
    s.poly([p1, q1, tip, q2, p2], m, bevel=1.0, normal=(-0.3, -0.3, 1))
    return tip


def guardian(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.4, sh_w=2.4)
    p = pose
    # far arm with the shield: behind everything else
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.9, 1.7, STEEL_D, bias=-0.12)
    s.capsule(b.elbowF, b.handF, 1.7, 1.5, STEEL_D, bias=-0.12)
    # far leg
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 2.2, 1.9, STEEL_D, bias=-0.14)
    s.capsule(b.kneeF, b.footF, 1.9, 1.7, STEEL_D, bias=-0.14)
    s.ellipse((b.footF[0] + 1.2, b.footF[1] - 0.2), 2.4, 1.4, LEATHER, bias=-0.14)
    # torso: breastplate
    s.newgroup()
    top = b.neck
    s.capsule(b.pelvis, lerp(b.pelvis, top, 0.85), 4.0, 4.6 + p.squash * 0.15, STEEL)
    # tabard: a crimson panel down the front, with the ember sign
    s.newgroup()
    tx, ty = b.pelvis
    lean = p.lean
    t0 = polar(b.pelvis, math.pi - lean, 5.5)
    pts = [polar(t0, math.pi / 2 - lean, -2.0), polar(t0, math.pi / 2 - lean, 3.2),
           (tx + 3.6 + p.cape * 0.4, ty + 7.0), (tx + 0.5 + p.cape * 0.8, ty + 7.6),
           (tx - 2.4 + p.cape * 1.2, ty + 6.8)]
    s.poly(pts, CRIMSON, bevel=1.4, curve=4.0, curve_axis=((tx + 0.6, ty), (0, 1)))
    s.newgroup()
    belt = polar(b.pelvis, math.pi - lean, 0.8)
    s.capsule(polar(belt, math.pi / 2, -3.6), polar(belt, math.pi / 2, 4.0), 0.9, 0.9, LEATHER)
    s.disc(polar(belt, math.pi / 2, 1.8), 0.9, BRASS)
    # ember sign on the tabard
    em = polar(b.pelvis, math.pi - lean, 3.0)
    em = (em[0] + 1.6, em[1] + 3.5)
    s.px(em[0], em[1], (255, 196, 92))
    s.px(em[0], em[1] - 1, (240, 140, 60))
    s.px(em[0] - 1, em[1], (200, 90, 40))
    s.px(em[0] + 1, em[1], (200, 90, 40))
    # pauldron of the far shoulder, peeking
    # near leg
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 2.3, 2.0, STEEL)
    s.disc(b.kneeN, 1.6, STEEL, bias=0.08)
    s.capsule(b.kneeN, b.footN, 2.0, 1.8, STEEL)
    s.ellipse((b.footN[0] + 1.3, b.footN[1] - 0.1), 2.6, 1.5, LEATHER)
    # head: helmet with a T visor and a plume
    s.newgroup()
    hx, hy = b.head_c
    s.capsule((hx - 0.5, hy + 2.5), (hx + 0.4, hy + 3.6), 2.6, 2.4, STEEL_D)   # gorget
    s.newgroup()
    s.ellipse((hx, hy), b.head_r, b.head_r * 1.08, STEEL)
    # visor slit: dark T
    s.newgroup()
    vx = hx + b.head_r * 0.35
    s.rect(vx - 0.5, hy - 0.6, 4.0, 1.2, Mat('#14101c', n=2, ambient=0.9, contour=False), bevel=0)
    s.rect(vx + 1.6, hy - 0.6, 1.2, 3.2, Mat('#14101c', n=2, ambient=0.9, contour=False), bevel=0)
    s.px(vx + 2.4, hy, (255, 214, 140))  # a glint of eye in the slit
    # crest ridge and plume
    s.newgroup()
    s.capsule((hx - 1.0, hy - b.head_r), (hx + 2.0, hy - b.head_r * 0.85), 0.9, 0.7, BRASS)
    s.newgroup()
    back = -2.0 - p.cape * 1.6
    s.capsule((hx - 0.6, hy - b.head_r - 0.8), (hx + back - 2.5, hy - b.head_r + 1.6), 1.4, 1.0, PLUME)
    s.capsule((hx + back - 2.5, hy - b.head_r + 1.6), (hx + back - 4.4, hy + 0.5), 1.0, 0.6, PLUME)
    # near arm: pauldron, arm, gauntlet, sword
    s.newgroup()
    s.ellipse((b.shN[0] - 0.3, b.shN[1] + 0.6), 3.0, 2.4, STEEL, bias=0.05)
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.7, 1.5, STEEL)
    s.capsule(b.elbowN, b.handN, 1.5, 1.6, STEEL)
    s.disc(b.handN, 1.5, LEATHER)
    sword(s, b.handN, b.fore_angN + p.wpn + 1.2)
    # the shield, on the far arm but held out front
    s.newgroup()
    sh = (b.handF[0] + 2.2, b.handF[1] - 1.5)
    s.ellipse(sh, 3.6, 6.2, SHIELD, ang=0.08, round_=0.55, bias=-0.04)
    s.ellipse(sh, 3.6, 6.2, BRASS, ang=0.08, round_=0.55, clip=~s.poly_mask(
        [(sh[0] - 9, sh[1] - 4.6), (sh[0] + 9, sh[1] - 4.6), (sh[0] + 9, sh[1] + 4.6), (sh[0] - 9, sh[1] + 4.6)]) )
    s.newgroup()
    s.disc((sh[0] + 0.6, sh[1]), 1.4, BRASS, bias=0.1)
    eye  # the visor glint stands in for the eye
    return s


# ---- the Shade ---------------------------------------------------------------

CLOAK = Mat('#2c6a6e', n=5, ambient=0.28)
CLOAK_D = Mat('#1f4a55', n=5, ambient=0.26)
CLOAK_IN = Mat('#3a2a3e', n=4, ambient=0.25)
SCARF = Mat('#3b3046', n=4, ambient=0.3)
DARK_LEATHER = Mat('#4a3630', n=4, ambient=0.3)
KNIFE = Mat('#c4ccd6', n=4, spec=0.9, shine=6, ambient=0.35)
STRAP = Mat('#7b5a3a', n=3, ambient=0.35)


def knife(s, hand, ang, length=6.5):
    s.newgroup()
    tip = polar(hand, ang, length)
    mid = polar(hand, ang + 0.18, length * 0.55)
    base1 = polar(hand, ang + math.pi / 2, 0.9)
    base2 = polar(hand, ang - math.pi / 2, 0.8)
    mid2 = polar(mid, ang + math.pi / 2, 1.3)
    s.poly([base1, mid2, tip, base2], KNIFE, bevel=0.8, normal=(-0.4, -0.2, 1))
    s.newgroup()
    s.capsule(polar(hand, ang + math.pi, 1.8), hand, 0.8, 0.8, DARK_LEATHER)


def shade(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.3, torso=8.0, thigh=5.8, shin=5.8)
    p = pose
    # cloak behind: a long shape trailing back from the shoulders
    s.newgroup()
    nx, ny = b.neck
    trail = 2.0 + p.cape * 4.0
    pts = [(nx - 1.0, ny - 0.5), (nx + 2.4, ny + 1.0), (b.pelvis[0] + 1.5, b.pelvis[1] + 5.0),
           (b.pelvis[0] - 1.5 - trail * 0.5, b.pelvis[1] + 8.5),
           (b.pelvis[0] - 3.5 - trail, b.pelvis[1] + 6.0 + p.cape),
           (b.pelvis[0] - 4.0 - trail * 0.8, b.pelvis[1] + 2.5),
           (nx - 4.0 - trail * 0.3, ny + 4.0)]
    s.poly(pts, CLOAK_D, bevel=2.0, bias=-0.08, curve=4.5, curve_axis=((nx - 1.2, ny), (0, 1)))
    # far arm and knife
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.4, 1.3, CLOAK_IN, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 1.3, 1.2, DARK_LEATHER, bias=-0.1)
    knife(s, b.handF, b.fore_angF + 1.3 + p.wpnF)
    # far leg
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 1.8, 1.5, DARK_LEATHER, bias=-0.14)
    s.capsule(b.kneeF, b.footF, 1.5, 1.4, DARK_LEATHER, bias=-0.14)
    s.ellipse((b.footF[0] + 1.0, b.footF[1] - 0.2), 2.1, 1.2, SCARF, bias=-0.1)
    # torso: a leather jerkin with straps
    s.newgroup()
    s.capsule(b.pelvis, lerp(b.pelvis, b.neck, 0.85), 3.0, 3.6, DARK_LEATHER)
    s.newgroup()
    a = polar(b.pelvis, math.pi - p.lean, 6.4)
    c = polar(b.pelvis, math.pi - p.lean, 1.0)
    s.line((a[0] - 2.0, a[1]), (c[0] + 2.6, c[1]), STRAP, width=1.0)
    s.disc((c[0] + 0.4, c[1] + 0.2), 0.8, Mat('#b8913c', n=3, spec=0.6))
    s.line((c[0] - 3.0, c[1] + 0.4), (c[0] + 3.0, c[1] + 0.4), STRAP, width=1.0)
    # near leg
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 1.9, 1.6, DARK_LEATHER)
    s.capsule(b.kneeN, b.footN, 1.6, 1.5, SCARF)
    s.ellipse((b.footN[0] + 1.1, b.footN[1] - 0.1), 2.2, 1.3, SCARF)
    # head: face, scarf and the hood over it
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx + 0.5, hy + 0.3), b.head_r * 0.9, b.head_r, SKIN)
    s.newgroup()
    s.poly([(hx - 1.0, hy + 0.6), (hx + b.head_r + 0.9, hy + 0.2), (hx + b.head_r + 0.6, hy + 3.6),
            (hx + 1.0, hy + 5.0), (hx - 2.5, hy + 4.0)], SCARF, bevel=1.4)
    s.newgroup()
    # hood: rounded with a point that falls back
    hood_back = -p.cape * 1.5
    pts = [(hx + b.head_r * 0.95, hy - 0.8), (hx + b.head_r * 0.4, hy - b.head_r - 0.6),
           (hx - 1.5, hy - b.head_r - 1.2), (hx - b.head_r - 2.4 + hood_back, hy - b.head_r + 0.6),
           (hx - b.head_r - 1.2, hy + 2.0), (hx - 1.2, hy + 4.4),
           (hx + 0.6, hy - 0.4), (hx + 2.5, hy - 1.8)]
    s.poly(pts, CLOAK, bevel=2.2, normal=(-0.1, -0.1, 1))
    # eyes: two bright pale eyes in the hood's shadow
    ex = hx + b.head_r * 0.55
    s.px(ex, hy - 0.4, (236, 240, 214))
    s.px(ex - 1, hy - 0.4, (40, 30, 48))
    # near arm: cloak sleeve, glove, knife
    s.newgroup()
    s.ellipse((b.shN[0], b.shN[1] + 0.8), 2.8, 2.6, CLOAK)
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.4, 1.3, CLOAK)
    s.capsule(b.elbowN, b.handN, 1.3, 1.3, DARK_LEATHER)
    knife(s, b.handN, b.fore_angN + 1.4 + p.wpn)
    return s


# ---- the Ash witch ------------------------------------------------------------

ROBE = Mat('#4b3a7a', n=6, ambient=0.28)
ROBE_D = Mat('#33285c', n=5, ambient=0.26)
GOLD = Mat('#d6a745', n=5, spec=0.6, shine=8, ambient=0.32)
HAIR = Mat('#dcd6e8', n=5, ambient=0.35)
WOOD = Mat('#6b4a2e', n=4, ambient=0.32)
EMBER = Mat('#ff9a3c', n=4, emissive=True, cols=[(200, 70, 30), (255, 140, 50), (255, 200, 110), (255, 246, 214)])
HAT = Mat('#3a2d63', n=5, ambient=0.26)


def witch(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.3, torso=8.2)
    p = pose
    hx, hy = b.head_c
    # hair falling behind
    s.newgroup()
    hb = -p.cape * 2.0
    s.poly([(hx - 1.0, hy - 2.0), (hx + 1.0, hy + 2.0), (hx - 1.0, hy + 9.0),
            (hx - 4.0 + hb, hy + 11.0), (hx - 6.0 + hb, hy + 6.0), (hx - 4.5, hy - 1.5)], HAIR, bevel=2.0)
    # far arm
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.6, 1.8, ROBE_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 1.9, 1.3, ROBE_D, bias=-0.1)
    # robe: a long bell from the chest to the ground; the legs only shape
    # its hem
    s.newgroup()
    top = lerp(b.pelvis, b.neck, 0.9)
    s.capsule(b.pelvis, top, 3.4, 3.4, ROBE)
    s.newgroup()
    gy = 44.0
    fx = max(b.footN[0], b.footF[0]) + 1.5
    bx = min(b.footN[0], b.footF[0]) - 2.0 - p.cape * 1.5
    w0 = polar(b.pelvis, math.pi / 2 - p.lean, 3.0)
    w1 = polar(b.pelvis, math.pi / 2 - p.lean, -3.4)
    hem = [(fx + 0.5, gy - 0.3), (lerp((bx, gy), (fx, gy), 0.66)[0], gy + 0.3),
           (lerp((bx, gy), (fx, gy), 0.33)[0], gy - 0.4), (bx - 0.5, gy)]
    pts = [w0, (fx + 1.0, gy - 3.0)] + hem + [(bx - 0.5, gy - 4.0), w1]
    s.poly(pts, ROBE, bevel=1.8, curve=4.5, curve_axis=((b.pelvis[0] + 0.4, b.pelvis[1]), (0, 1)))
    # gold hem band
    s.newgroup()
    band = s.poly_mask(pts) & (s.Y > gy - 2.2) & (s.Y < gy - 0.6)
    s._write(band, s.N[..., 0] * 0, s.N[..., 1] * 0 - 0.2, s.N[..., 2] * 0 + 1, GOLD)
    # sash
    s.newgroup()
    sash = polar(b.pelvis, math.pi - p.lean, 1.4)
    s.capsule(polar(sash, math.pi / 2, -3.4), polar(sash, math.pi / 2, 3.6), 0.9, 0.9, GOLD)
    s.capsule((sash[0] + 1.6, sash[1]), (sash[0] + 2.2 + p.cape * 0.5, sash[1] + 4.8), 0.6, 0.5, GOLD)
    # face
    s.newgroup()
    s.ellipse((hx + 0.4, hy + 0.4), b.head_r * 0.88, b.head_r * 0.98, SKIN)
    # fringe
    s.newgroup()
    s.poly([(hx - 3.6, hy - 1.0), (hx - 0.2, hy - 3.6), (hx + 3.6, hy - 2.2), (hx + 2.0, hy - 1.0),
            (hx + 0.2, hy - 1.6), (hx - 1.6, hy + 2.6)], HAIR, bevel=1.4)
    # eyes: ember-lit
    ex = hx + b.head_r * 0.5
    s.px(ex, hy + 0.4, (255, 170, 80))
    s.px(ex, hy + 1.4, (110, 60, 60))
    # the hat: wide brim, tall cone bent back
    s.newgroup()
    br = hy - 2.4
    s.ellipse((hx + 0.4, br), 7.2, 1.5, HAT, ang=-0.06, round_=0.7)
    s.newgroup()
    bend = -p.cape * 1.5
    cone = [(hx - 3.4, br - 0.4), (hx - 1.6, br - 6.0), (hx - 3.0 + bend, br - 9.0),
            (hx - 6.5 + bend, br - 9.6), (hx - 3.6 + bend, br - 8.0), (hx + 0.6, br - 5.6),
            (hx + 4.0, br - 0.4)]
    s.poly(cone, HAT, bevel=1.8, curve=3.5, curve_axis=((hx + 0.2, br), (0, 1)))
    s.newgroup()
    s.poly([(hx - 3.2, br - 0.6), (hx + 3.8, br - 0.6), (hx + 3.4, br - 2.0), (hx - 2.8, br - 2.0)],
           GOLD, bevel=0.8)
    # near arm: a wide sleeve, and the staff with the ember crystal
    s.newgroup()
    sa = b.fore_angN
    st = math.pi - 0.12 + (sa - 0.47) * 0.85 + p.wpn
    staff_top = polar(b.handN, st, 13.5)
    staff_bot = polar(b.handN, st + math.pi, 8.0)
    s.capsule(staff_bot, staff_top, 0.8, 0.9, WOOD)
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.8, 2.0, ROBE)
    s.poly([b.elbowN, polar(b.elbowN, sa - 0.5, 4.2), polar(b.handN, sa + 1.6, 2.6),
            polar(b.elbowN, sa + 1.6, 2.0)], ROBE, bevel=1.4)
    s.disc(b.handN, 1.3, SKIN)
    s.newgroup()
    # the claw at the top of the staff, holding the crystal
    s.capsule(staff_top, polar(staff_top, st + 0.5, 2.4), 0.6, 0.4, WOOD)
    s.capsule(staff_top, polar(staff_top, st - 0.5, 2.4), 0.6, 0.4, WOOD)
    s.newgroup()
    cr = polar(staff_top, st, 2.4)
    s.poly([(cr[0], cr[1] - 2.6), (cr[0] + 1.6, cr[1]), (cr[0], cr[1] + 2.2), (cr[0] - 1.6, cr[1])],
           EMBER, bevel=0.8)
    s.px(cr[0] - 0.5, cr[1] - 0.8, (255, 255, 236))
    s.glow.append((cr[0], cr[1], 3, (255, 150, 60)))
    return s


# ---- the Lamplighter ------------------------------------------------------------

COAT = Mat('#a7782f', n=5, ambient=0.3)
COAT_D = Mat('#7b5527', n=5, ambient=0.28)
VEST = Mat('#3c4a3a', n=4, ambient=0.3)
BRIM = Mat('#3b2b25', n=5, ambient=0.28)
BEARD = Mat('#8e8274', n=4, ambient=0.35)
IRON = Mat('#5b5f6e', n=5, spec=0.5, shine=8, ambient=0.3)
GLASS = Mat('#ffd27a', n=4, emissive=True, cols=[(210, 120, 40), (255, 186, 80), (255, 226, 150), (255, 250, 228)])


def lamplighter(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.4, torso=8.0, thigh=5.6, shin=5.6)
    p = pose
    hx, hy = b.head_c
    # far arm with the hook-hammer
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.8, 1.7, COAT_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 1.7, 1.5, COAT_D, bias=-0.1)
    s.newgroup()
    ha = b.fore_angF + 1.3 + p.wpnF
    head = polar(b.handF, ha, 6.0)
    s.capsule(polar(b.handF, ha + math.pi, 1.5), head, 0.7, 0.7, WOOD, bias=-0.1)
    s.capsule(polar(head, ha + math.pi / 2, 1.8), polar(head, ha - math.pi / 2, 2.4), 1.3, 1.0, IRON, bias=-0.08)
    # far leg
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 2.0, 1.8, VEST, bias=-0.14)
    s.capsule(b.kneeF, b.footF, 1.8, 1.7, BRIM, bias=-0.14)
    s.ellipse((b.footF[0] + 1.2, b.footF[1] - 0.3), 2.4, 1.5, BRIM, bias=-0.1)
    # coat tails behind
    s.newgroup()
    tail = p.cape * 2.5
    s.poly([(b.pelvis[0] - 3.5, b.pelvis[1] - 3.0), (b.pelvis[0] + 3.0, b.pelvis[1] - 1.0),
            (b.pelvis[0] + 2.0, b.pelvis[1] + 7.0), (b.pelvis[0] - 1.0 - tail * 0.4, b.pelvis[1] + 8.2),
            (b.pelvis[0] - 4.4 - tail, b.pelvis[1] + 6.6)], COAT_D, bevel=1.6, bias=-0.06,
           curve=4.0, curve_axis=((b.pelvis[0], b.pelvis[1]), (0, 1)))
    # torso: vest and coat
    s.newgroup()
    s.capsule(b.pelvis, lerp(b.pelvis, b.neck, 0.85), 4.0, 4.4, COAT)
    s.newgroup()
    v0 = polar(b.pelvis, math.pi - p.lean, 6.8)
    s.poly([(v0[0] + 1.0, v0[1]), (v0[0] + 3.8, v0[1] + 1.5), (b.pelvis[0] + 4.0, b.pelvis[1] + 0.5),
            (b.pelvis[0] + 1.6, b.pelvis[1] + 1.0)], VEST, bevel=1.0)
    for k in range(3):
        bt = lerp((v0[0] + 2.8, v0[1] + 2.0), (b.pelvis[0] + 3.0, b.pelvis[1]), k / 2.5)
        s.px(bt[0], bt[1], (226, 190, 110))
    # near leg
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 2.1, 1.8, VEST)
    s.capsule(b.kneeN, b.footN, 1.9, 1.8, BRIM)
    s.ellipse((b.footN[0] + 1.3, b.footN[1] - 0.2), 2.6, 1.6, BRIM)
    # head: face with a grey beard, the wide hat
    s.newgroup()
    s.ellipse((hx + 0.4, hy + 0.5), b.head_r * 0.9, b.head_r, SKIN)
    s.newgroup()
    s.poly([(hx - 1.4, hy + 0.8), (hx + 2.0, hy + 1.6), (hx + b.head_r + 0.6, hy + 1.4),
            (hx + b.head_r - 0.2, hy + 4.0), (hx + 1.4, hy + 6.2), (hx - 1.4, hy + 4.0)], BEARD, bevel=1.4)
    s.px(hx + b.head_r * 0.55, hy - 0.2, EYE)
    s.px(hx + b.head_r * 0.85, hy + 1.6, (190, 120, 100))   # the nose
    s.newgroup()
    br = hy - 2.2
    s.ellipse((hx + 0.6, br), 7.8, 1.8, BRIM, ang=-0.04, round_=0.6)
    s.newgroup()
    s.poly([(hx - 3.8, br - 0.2), (hx - 3.4, br - 5.0), (hx + 3.6, br - 5.4), (hx + 4.4, br - 0.2)],
           BRIM, bevel=1.6, curve=4.0, curve_axis=((hx + 0.3, br), (0, 1)))
    s.newgroup()
    s.poly([(hx - 3.7, br - 0.8), (hx + 4.3, br - 0.8), (hx + 4.1, br - 2.0), (hx - 3.6, br - 2.0)],
           Mat('#9c3b2b', n=3), bevel=0.6)
    # near arm: holds the lantern pole over the shoulder, lantern ahead
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.8, 1.7, COAT)
    s.capsule(b.elbowN, b.handN, 1.7, 1.6, COAT)
    s.disc(b.handN, 1.5, SKIN)
    s.newgroup()
    pa = math.pi - 0.5 + (b.fore_angN - 0.47) * 0.6 + p.wpn
    pole_top = polar(b.handN, pa, 13.0)
    pole_bot = polar(b.handN, pa + math.pi, 3.0)
    s.capsule(pole_bot, pole_top, 0.7, 0.7, WOOD)
    # the lantern hangs from the pole's end on a hook
    s.newgroup()
    sw = p.cape * 0.25
    hook = pole_top
    lc = (hook[0] + 0.4 + sw * 3, hook[1] + 4.8)
    s.line(hook, (lc[0], lc[1] - 2.6), IRON, width=0.8)
    s.newgroup()
    s.poly([(lc[0] - 2.2, lc[1] - 1.6), (lc[0] + 2.2, lc[1] - 1.6), (lc[0] + 1.8, lc[1] + 2.6),
            (lc[0] - 1.8, lc[1] + 2.6)], GLASS, bevel=0.6)
    s.newgroup()
    s.capsule((lc[0] - 2.4, lc[1] - 2.2), (lc[0] + 2.4, lc[1] - 2.2), 0.9, 0.9, IRON)
    s.capsule((lc[0] - 2.0, lc[1] + 3.0), (lc[0] + 2.0, lc[1] + 3.0), 0.8, 0.8, IRON)
    s.line((lc[0], lc[1] - 1.4), (lc[0], lc[1] + 2.6), IRON, width=0.7)
    s.px(lc[0] - 1, lc[1] - 0.4, (255, 255, 240))
    s.glow.append((lc[0], lc[1], 4, (255, 190, 90)))
    return s


CLASSES = {
    'guardian': guardian,
    'shade': shade,
    'witch': witch,
    'lamplighter': lamplighter,
}


def frames(fn):
    out = {}
    out['idle'] = [fn(rig.idle(i)).render() for i in range(6)]
    out['walk'] = [fn(rig.walk(i)).render() for i in range(6)]
    out['attack'] = [fn(rig.attack(i)).render() for i in range(5)]
    out['cast'] = [fn(rig.cast(i)).render() for i in range(4)]
    out['hurt'] = [fn(rig.hurt(0)).render()]
    return out


if __name__ == '__main__':
    import sys
    from PIL import Image
    rows = []
    for name, fn in CLASSES.items():
        fr = frames(fn)
        rows.append(fr['idle'][:3] + fr['walk'][::2] + fr['attack'][1:4] + fr['cast'][2:3])
    w = len(rows[0])
    im = Image.new('RGBA', (W * w, H * len(rows)), (34, 30, 44, 255))
    for r, row in enumerate(rows):
        for c, f in enumerate(row):
            im.alpha_composite(px.to_image(f), (c * W, r * H))
    im = im.resize((im.width * 5, im.height * 5), Image.NEAREST)
    im.save(sys.argv[1] if len(sys.argv) > 1 else '/tmp/heroes.png')
