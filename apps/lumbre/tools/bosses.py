"""The four guardians of the Ascua, one at the end of every theme.

Drawn on the same rig as everyone else at twice the resolution (K = 2: a
96 x 96 frame for a 48-unit figure), so they are as big as two cells and
have twice the detail.

- the Bone Abbess (crypt): a skeletal abbess in a black habit and veil,
  a candelabrum for a crozier; she raises the dead.
- Mother Mycel (caves): a mushroom as big as a house with a sleeping face
  in its stalk, glowing gills; spores and beetles come from her.
- the Drowned King (flooded ruins): bloated, crowned, a trident and a
  cloak of kelp; he sinks and comes up elsewhere.
- the Ash Smith (forge): a giant in black plate with molten seams and a
  hammer that sets the floor on fire.
"""
import math

import px
from px import Mat, Sprite, polar, lerp
import rig
import props

K = 2.0
W, H = 96, 96

HABIT = Mat('#2a2432', n=6, ambient=0.25)
HABIT_L = Mat('#3a3346', n=6, ambient=0.25)
VEIL = Mat('#d8d4e0', n=5, ambient=0.35)
BONE = Mat('#dccfae', n=6, ambient=0.3)
GOLD = Mat('#d8a840', n=6, spec=0.7, shine=8, ambient=0.3)
SOUL = (130, 255, 210)


def abbess(pose, i=0):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=3.8, torso=10.0, thigh=6.4, shin=6.6, upper=5.2, fore=5.0)
    p = pose
    # the habit: a long bell to the floor, its hem in tatters
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 1.4, 1.6, HABIT, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 1.6, 1.2, HABIT, bias=-0.1)
    s.newgroup()
    gy = 44
    px_ = b.pelvis[0]
    hem = []
    for k in range(9):
        x = px_ - 7 - p.cape * 1.5 + k * 1.9
        hem.append((x, gy + (0.6 if k % 2 else -1.4) + math.sin(i * 1.5 + k) * 0.6))
    pts = [polar(b.neck, math.pi / 2 - p.lean, 3.6)] + list(reversed(hem)) + \
          [polar(b.neck, math.pi / 2 - p.lean, -3.8)]
    pts = [pts[0], (px_ + 6.5, gy - 6)] + pts[1:-1] + [(px_ - 7.5 - p.cape, gy - 8), pts[-1]]
    s.poly(pts, HABIT, bevel=2.0, curve=5.0, curve_axis=((px_ + 0.5, b.pelvis[1]), (0, 1)))
    # a scapular down the front, with a gold ember sign
    s.newgroup()
    c0 = polar(b.neck, math.pi - p.lean, -1.0)
    s.poly([(c0[0] + 0.5, c0[1]), (c0[0] + 3.2, c0[1]), (px_ + 4.6, gy - 4), (px_ + 1.6, gy - 4)],
           HABIT_L, bevel=1.0)
    s.newgroup()
    em = lerp(c0, (px_ + 3.0, gy - 4), 0.35)
    s.poly([(em[0] + 0.9, em[1] - 1.8), (em[0] + 2.2, em[1]), (em[0] + 0.9, em[1] + 1.8), (em[0] - 0.4, em[1])],
           GOLD, bevel=0.6)
    # rosary of little skulls
    for k in range(5):
        q = lerp((b.neck[0] - 1.5, b.neck[1] + 1), (px_ + 2.5, b.pelvis[1] + 1), k / 4)
        s.newgroup()
        s.disc(q, 0.7, BONE)
    # the head: a skull under a veil and a white wimple
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx - 0.4, hy + 0.4), 4.8, 5.2, VEIL)
    s.newgroup()
    s.ellipse((hx + 0.6, hy + 0.4), 3.0, 3.4, BONE)
    s.px(hx + 1.6, hy - 0.2, (20, 14, 26))
    s.px(hx + 2.6, hy - 0.2, (20, 14, 26))
    s.px(hx + 2.1, hy - 0.2, SOUL)
    s.px(hx + 2.4, hy + 2.2, (60, 50, 50))
    s.newgroup()
    s.poly([(hx - 5.0, hy - 1.5), (hx - 2.0, hy - 5.8), (hx + 3.0, hy - 5.8), (hx + 4.6, hy - 2.4),
            (hx + 2.0, hy - 3.6), (hx - 1.6, hy - 2.6), (hx - 2.8, hy + 2.0), (hx - 3.4 - p.cape * 1.2, hy + 9.0),
            (hx - 6.6 - p.cape * 1.6, hy + 7.0)], HABIT, bevel=1.6)
    s.glow.append((hx + 2.1, hy - 0.2, 1, SOUL))
    # the near arm with the candelabrum
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 1.5, 1.7, HABIT)
    s.capsule(b.elbowN, b.handN, 1.7, 1.3, HABIT)
    s.newgroup()
    s.disc(b.handN, 1.0, BONE)
    st = math.pi - 0.08 + (b.fore_angN - 0.47) * 0.8
    top = polar(b.handN, st, 16)
    bot = polar(b.handN, st + math.pi, 10)
    s.newgroup()
    s.capsule(bot, top, 0.6, 0.7, GOLD)
    s.newgroup()
    arm_l = (top[0] - 4.0, top[1] + 1.0)
    arm_r = (top[0] + 4.0, top[1] + 1.0)
    s.capsule(arm_l, arm_r, 0.6, 0.6, GOLD)
    for q in (arm_l, top, arm_r):
        s.newgroup()
        s.capsule((q[0], q[1] - 0.2), (q[0], q[1] - 2.6), 0.7, 0.7, Mat('#e8e0c8', n=4))
        props.flame(s, (q[0], q[1] - 2.8), 2.6, i % 6, seed=q[0])
    return s


# ---- Mother Mycel ----------------------------------------------------------------

MCAP = Mat('#5a2e7a', n=7, ambient=0.28)
MSPOT = Mat('#bfffd0', emissive=True, contour=False,
            cols=[(80, 180, 140), (140, 240, 190), (210, 255, 230)])
MSTALK = Mat('#d6c8b0', n=6, ambient=0.3)
MGILL = Mat('#3a1e48', n=4, ambient=0.3)
MROOT = Mat('#8a7a6a', n=5, ambient=0.28)


def mycel(i, mode='idle'):
    s = Sprite(W, H, K)
    t = i / 4 * 2 * math.pi
    breath = math.sin(t) * 0.5 + 0.5
    if mode == 'attack':
        breath = [0.2, 1.2, 1.6, 0.6][i % 4]
    gy = 45
    cx = 24
    # roots and little mushrooms around the foot
    for k, a in enumerate((-1.1, -0.5, 0.4, 0.9, 1.3)):
        s.newgroup()
        s.capsule((cx + a * 4, gy - 3), (cx + a * 13, gy - 0.5 + abs(a) * 0.5), 1.6, 0.7, MROOT, bias=-0.1)
    for (dx, h, r) in ((-14, 4, 2.2), (15, 5, 2.6), (-9, 3, 1.6), (11, 3, 1.4)):
        s.newgroup()
        s.capsule((cx + dx, gy), (cx + dx, gy - h), 0.7, 0.6, MSTALK)
        s.newgroup()
        s.ellipse((cx + dx, gy - h), r, r * 0.7, MCAP, clip=s.Y < gy - h + 0.4)
        s.px(cx + dx, gy - h - r * 0.4, (200, 255, 220))
    # the stalk with a sleeping face
    s.newgroup()
    s.capsule((cx, gy - 2), (cx + 0.5, gy - 20), 7.5, 5.8, MSTALK)
    s.newgroup()
    s.ellipse((cx + 0.5, gy - 16), 8.0, 1.8, MSTALK, bias=0.06)
    fy = gy - 10
    awake = mode == 'attack' or mode == 'hurt'
    for ex in (-2.6, 3.2):
        if awake:
            s.newgroup()
            s.ellipse((cx + ex, fy - 2), 1.4, 1.0, Mat('#000', cols=[(30, 10, 30)], contour=False))
            s.px(cx + ex + 0.2, fy - 2.1, (255, 240, 120))
        else:
            s.newgroup()
            s.line((cx + ex - 1.2, fy - 2), (cx + ex + 1.2, fy - 1.6), Mat('#6a5a50', n=3), width=0.5)
    s.newgroup()
    mo = 0.6 + (2.0 if awake and mode == 'attack' and i in (1, 2) else breath * 0.4)
    s.ellipse((cx + 0.5, fy + 2.5), 2.2, mo, Mat('#000', cols=[(40, 16, 40)], contour=False))
    # the cap: huge, gills under it
    s.newgroup()
    cy = gy - 28 - breath * 0.8
    rx = 21 + breath * 1.0
    s.ellipse((cx + 0.5, cy + 4.0), rx * 0.92, 3.2, MGILL)
    s.newgroup()
    s.ellipse((cx + 0.5, cy), rx, 13 + breath * 0.6, MCAP, clip=s.Y < cy + 4.2)
    for (dx, dy, r) in ((-12, -1, 2.0), (-5, -7, 2.4), (3, -10, 2.0), (10, -5, 2.6), (16, 0, 1.6),
                        (-16, 2, 1.4), (5, -2, 1.6), (-1, 1, 1.2)):
        s.newgroup()
        s.disc((cx + 0.5 + dx, cy + dy), r, MSPOT)
    s.glow.append((cx, cy, 10, (150, 255, 200)))
    if mode == 'attack' and i in (1, 2, 3):
        for k in range(6):
            a = k * 1.05 + i
            s.newgroup()
            s.disc((cx + math.cos(a) * (10 + i * 4), cy + 6 + math.sin(a) * 4 - i * 2), 1.2, MSPOT)
    return s


# ---- the Drowned King ----------------------------------------------------------------

KFLESH = Mat('#6e8e86', n=6, ambient=0.3)
KFLESH_D = Mat('#4e6a64', n=6, ambient=0.28)
KELP = Mat('#2e5a3a', n=5, ambient=0.3)
CORAL = Mat('#c86a5a', n=5, ambient=0.3)
PEARL = (240, 240, 255)


def drowned_king(pose, i=0):
    s = Sprite(W, H, K)
    b = rig.Body(pose.copy(lean=pose.lean + 0.1), head_r=4.4, torso=9.0, thigh=6.0, shin=6.0,
                 upper=5.4, fore=5.0)
    p = pose
    # cloak of kelp behind
    s.newgroup()
    n = b.neck
    pts = [(n[0] + 2, n[1]), (n[0] - 3, n[1] - 1)]
    for k in range(6):
        pts.append((n[0] - 6 - k * 0.6 - p.cape * 2, n[1] + 4 + k * 4 + math.sin(i + k) * 0.8))
    pts += [(n[0] - 2 + p.cape, 44), (n[0] + 3, n[1] + 12)]
    s.poly(pts, KELP, bevel=1.6, bias=-0.05)
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 2.4, 2.0, KFLESH_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 2.0, 1.8, KFLESH_D, bias=-0.1)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 2.8, 2.4, KFLESH_D, bias=-0.12)
    s.capsule(b.kneeF, b.footF, 2.4, 2.2, KFLESH_D, bias=-0.12)
    s.newgroup()
    # a bloated belly
    s.capsule(b.pelvis, lerp(b.pelvis, b.neck, 0.85), 5.6, 5.0, KFLESH)
    s.newgroup()
    s.ellipse((b.pelvis[0] + 1.8, b.pelvis[1] - 3.5), 5.4, 5.8, KFLESH)
    # barnacles and coral
    for (dx, dy) in ((-2, -6), (3, -1), (-3, 0), (4, -6)):
        s.newgroup()
        s.disc((b.pelvis[0] + dx, b.pelvis[1] + dy), 0.9, Mat('#d8d0c0', n=3), nz_boost=0.3)
    s.newgroup()
    s.capsule((b.neck[0] + 2, b.neck[1] + 2), (b.neck[0] + 4, b.neck[1] - 1), 0.6, 0.4, CORAL)
    # a belt of rope, a loincloth of sailcloth
    s.newgroup()
    s.poly([(b.pelvis[0] - 5, b.pelvis[1]), (b.pelvis[0] + 6, b.pelvis[1] + 0.5), (b.pelvis[0] + 4, b.pelvis[1] + 7),
            (b.pelvis[0] - 4, b.pelvis[1] + 6)], Mat('#6a6450', n=5), bevel=1.2)
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 3.0, 2.6, KFLESH)
    s.capsule(b.kneeN, b.footN, 2.6, 2.4, KFLESH)
    s.ellipse((b.footN[0] + 1.4, b.footN[1]), 3.0, 1.2, KFLESH)
    # head: puffy, a beard of weed, the crown
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx, hy), b.head_r * 1.05, b.head_r, KFLESH)
    s.newgroup()
    s.poly([(hx - 2, hy + 1), (hx + 4.6, hy + 0.5), (hx + 3.5, hy + 6), (hx + 1.5, hy + 4), (hx, hy + 7),
            (hx - 1.5, hy + 4)], KELP, bevel=1.0)
    s.px(hx + 2.6, hy - 0.6, (230, 255, 230))
    s.px(hx + 2.6, hy - 0.2, (60, 90, 80))
    s.newgroup()
    cr = hy - b.head_r * 0.8
    s.poly([(hx - 3.6, cr + 1), (hx - 3.6, cr - 2.6), (hx - 2.2, cr - 1), (hx - 0.8, cr - 3.6), (hx + 0.6, cr - 1),
            (hx + 2.0, cr - 3.4), (hx + 3.2, cr - 0.8), (hx + 4.2, cr - 2.4), (hx + 4.2, cr + 1)], GOLD, bevel=0.8)
    s.px(hx - 0.8, cr - 2.6, PEARL)
    s.px(hx + 2.0, cr - 2.4, (120, 220, 255))
    # the trident
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 2.2, 2.0, KFLESH)
    s.capsule(b.elbowN, b.handN, 2.0, 1.8, KFLESH)
    s.newgroup()
    ta = math.pi - 0.15 + (b.fore_angN - 0.47) * 0.9 + p.wpn
    top = polar(b.handN, ta, 15)
    bot = polar(b.handN, ta + math.pi, 7)
    s.capsule(bot, top, 0.6, 0.6, Mat('#7a8a7a', n=5, spec=0.5))
    s.newgroup()
    tri = Mat('#a8b8a8', n=5, spec=0.8, shine=6)
    cb = polar(top, ta + math.pi, 1.0)
    s.capsule(polar(cb, ta + math.pi / 2, 2.6), polar(cb, ta - math.pi / 2, 2.6), 0.5, 0.5, tri)
    for d in (-2.4, 0, 2.4):
        q = polar(cb, ta + math.pi / 2, d)
        s.capsule(q, polar(q, ta, 4.0 if d == 0 else 3.0), 0.5, 0.2, tri)
    s.disc(b.handN, 1.6, KFLESH)
    return s


# ---- the Ash Smith ----------------------------------------------------------------------

PLATE = Mat('#3a3640', n=7, spec=0.5, shine=8, ambient=0.22)
PLATE_D = Mat('#2a262e', n=6, spec=0.4, shine=8, ambient=0.2)
MOLTEN = Mat('#ff8030', emissive=True, contour=False,
             cols=[(190, 50, 20), (240, 110, 30), (255, 180, 70), (255, 236, 170)])
APRON = Mat('#5a3a28', n=5, ambient=0.28)


def smith(pose, i=0):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.0, torso=10.0, thigh=6.6, shin=6.8, upper=6.0, fore=5.6)
    p = pose
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 2.6, 2.4, PLATE_D, bias=-0.08)
    s.capsule(b.elbowF, b.handF, 2.4, 2.6, PLATE_D, bias=-0.08)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 3.0, 2.7, PLATE_D, bias=-0.1)
    s.capsule(b.kneeF, b.footF, 2.8, 2.6, PLATE_D, bias=-0.1)
    s.ellipse((b.footF[0] + 1.6, b.footF[1]), 3.4, 1.5, PLATE_D, bias=-0.1)
    s.newgroup()
    top = lerp(b.pelvis, b.neck, 0.95)
    s.capsule(b.pelvis, top, 5.6, 6.6, PLATE)
    # molten seams across the chest
    s.newgroup()
    c = lerp(b.pelvis, b.neck, 0.55)
    s.line((c[0] - 4, c[1] - 3), (c[0] + 4.5, c[1] - 2), MOLTEN, width=0.8)
    s.line((c[0] - 2, c[1] + 1.5), (c[0] + 5, c[1] + 2.5), MOLTEN, width=0.7)
    s.line((c[0] + 1, c[1] - 6), (c[0] + 2, c[1] + 4), MOLTEN, width=0.6)
    s.glow.append((c[0] + 1, c[1], 6, (255, 130, 50)))
    # leather apron
    s.newgroup()
    s.poly([(b.pelvis[0] - 1, b.pelvis[1] - 6), (b.pelvis[0] + 6.5, b.pelvis[1] - 5), (b.pelvis[0] + 7, b.pelvis[1] + 9),
            (b.pelvis[0] + 0.5, b.pelvis[1] + 9.5)], APRON, bevel=1.4, curve=4.0,
           curve_axis=((b.pelvis[0] + 3, b.pelvis[1]), (0, 1)))
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 3.2, 2.8, PLATE)
    s.disc(b.kneeN, 2.4, PLATE, bias=0.06)
    s.capsule(b.kneeN, b.footN, 2.9, 2.7, PLATE)
    s.ellipse((b.footN[0] + 1.8, b.footN[1]), 3.6, 1.6, PLATE)
    # the helm with horns and a molten visor
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx, hy), b.head_r * 1.1, b.head_r * 1.15, PLATE)
    s.newgroup()
    s.rect(hx + 0.4, hy - 0.4, 4.2, 1.3, MOLTEN, bevel=0)
    s.newgroup()
    s.poly([(hx - 2, hy - 3.6), (hx - 7, hy - 7), (hx - 8.6, hy - 12), (hx - 5, hy - 8), (hx - 0.4, hy - 4.8)],
           Mat('#c8b490', n=5), bevel=0.8)
    s.newgroup()
    s.poly([(hx + 1.6, hy - 4.2), (hx + 4.6, hy - 9), (hx + 7.4, hy - 11), (hx + 5.2, hy - 7), (hx + 3.6, hy - 3.6)],
           Mat('#c8b490', n=5), bevel=0.8)
    # pauldrons
    s.newgroup()
    s.ellipse((b.shN[0] - 0.4, b.shN[1] + 0.8), 4.6, 3.6, PLATE, bias=0.05)
    # the hammer
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 2.4, 2.2, PLATE)
    s.capsule(b.elbowN, b.handN, 2.2, 2.5, PLATE)
    s.newgroup()
    ha = b.fore_angN + 1.3 + p.wpn
    head = polar(b.handN, ha, 12)
    s.capsule(polar(b.handN, ha + math.pi, 3), head, 0.9, 0.9, Mat('#4a3a2a', n=4))
    s.newgroup()
    a1 = polar(head, ha + math.pi / 2, 4.6)
    a2 = polar(head, ha - math.pi / 2, 4.6)
    s.capsule(a1, a2, 3.0, 3.0, PLATE, round_=0.5)
    s.newgroup()
    s.line(polar(a1, ha, 2.0), polar(a2, ha, 2.0), MOLTEN, width=0.7)
    s.disc(b.handN, 2.2, PLATE_D)
    return s


def humanoid_anims(fn, slow=False):
    w = (lambda i: rig.walk(i).copy(hipN=rig.walk(i).hipN * 0.6, hipF=rig.walk(i).hipF * 0.6)) if slow else rig.walk
    return {
        'idle': [fn(rig.idle(i, 4), i) for i in range(4)],
        'move': [fn(w(i), i) for i in range(6)],
        'attack': [fn(rig.attack(i), i) for i in range(5)],
        'cast': [fn(rig.cast(i), i) for i in range(4)],
        'hurt': [fn(rig.hurt(0), 0)],
    }


BOSSES = {
    'abbess': lambda: humanoid_anims(abbess),
    'mycel': lambda: {'idle': [mycel(i) for i in range(4)], 'move': [mycel(i) for i in range(4)],
                      'attack': [mycel(i, 'attack') for i in range(4)],
                      'cast': [mycel(i, 'attack') for i in range(4)], 'hurt': [mycel(0, 'hurt')]},
    'king': lambda: humanoid_anims(drowned_king, slow=True),
    'smith': lambda: humanoid_anims(smith, slow=True),
}


if __name__ == '__main__':
    import sys
    from PIL import Image
    rows = []
    for n, f in BOSSES.items():
        a = f()
        rows.append(a['idle'][:2] + a['move'][1:2] + a['attack'][1:4] + a['cast'][2:3])
    im = Image.new('RGBA', (W * 7, H * len(rows)), (34, 30, 44, 255))
    for r, row in enumerate(rows):
        for c, fr in enumerate(row):
            im.alpha_composite(px.to_image(fr.render()), (c * W, r * H))
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(sys.argv[1] if len(sys.argv) > 1 else '/tmp/bo.png')
