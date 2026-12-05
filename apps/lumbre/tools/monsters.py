"""The monsters, drawn like the heroes: shapes on a pose, frame by frame.

Each monster has the same set of animations the engine asks for: idle,
move, attack, hurt (one frame) and death. Quadrupeds and floaters have
their own little rigs here; the walking dead use the heroes' (rig.py).
"""
import math

import numpy as np

import px
from px import Mat, Sprite, polar, lerp
import rig

K = 1.2
W, H = 56, 56

BONE = Mat('#d6caa8', n=5, ambient=0.3)
BONE_D = Mat('#a89a7c', n=5, ambient=0.28)
RUST = Mat('#8a5a3a', n=4, spec=0.3, shine=6, ambient=0.28)
SOUL = (120, 255, 200)


# ---- the skeleton -------------------------------------------------------------

def skeleton(pose):
    s = Sprite(W, H, K)
    b = rig.Body(pose, head_r=4.0, torso=8.4, thigh=6.0, shin=6.0)
    p = pose
    # far limbs
    s.newgroup()
    s.capsule(b.shF, b.elbowF, 0.9, 0.8, BONE_D, bias=-0.1)
    s.capsule(b.elbowF, b.handF, 0.8, 0.8, BONE_D, bias=-0.1)
    s.disc(b.handF, 1.0, BONE_D, bias=-0.1)
    s.newgroup()
    s.capsule(b.hipF, b.kneeF, 1.0, 0.9, BONE_D, bias=-0.12)
    s.capsule(b.kneeF, b.footF, 0.9, 0.8, BONE_D, bias=-0.12)
    s.ellipse((b.footF[0] + 1.0, b.footF[1]), 2.0, 0.9, BONE_D, bias=-0.12)
    # spine, pelvis and ribs
    s.newgroup()
    s.capsule(b.pelvis, b.neck, 0.9, 0.9, BONE)
    s.newgroup()
    s.ellipse((b.pelvis[0] + 0.3, b.pelvis[1] + 0.3), 2.8, 1.8, BONE)
    ribs_top = lerp(b.pelvis, b.neck, 0.86)
    for k in range(4):
        s.newgroup()
        c = lerp(lerp(b.pelvis, b.neck, 0.4), ribs_top, k / 3)
        wdt = 3.2 - abs(k - 1.6) * 0.5
        s.capsule((c[0] - wdt * 0.4, c[1] - 0.4), (c[0] + wdt, c[1] + 0.9), 0.65, 0.55, BONE)
    # a tatter of shroud hanging from the hips
    s.newgroup()
    px_, py_ = b.pelvis
    s.poly([(px_ - 2.6, py_ - 0.4), (px_ + 2.8, py_ - 0.6), (px_ + 2.0 + p.cape, py_ + 4.8),
            (px_ + 0.5, py_ + 3.4), (px_ - 1.0 + p.cape, py_ + 5.6), (px_ - 2.8, py_ + 3.0)],
           Mat('#4c4438', n=4, ambient=0.3), bevel=1.0)
    # near leg
    s.newgroup()
    s.capsule(b.hipN, b.kneeN, 1.0, 0.9, BONE)
    s.disc(b.kneeN, 1.1, BONE)
    s.capsule(b.kneeN, b.footN, 0.9, 0.8, BONE)
    s.ellipse((b.footN[0] + 1.1, b.footN[1]), 2.1, 0.9, BONE)
    # skull
    s.newgroup()
    hx, hy = b.head_c
    s.ellipse((hx, hy - 0.4), b.head_r, b.head_r * 0.95, BONE)
    s.newgroup()
    s.poly([(hx + 0.2, hy + 1.6), (hx + 3.8, hy + 1.2), (hx + 3.4, hy + 4.0), (hx + 0.6, hy + 4.2)],
           BONE, bevel=1.0)
    s.px(hx + 2.0, hy - 0.4, (20, 16, 26))
    s.px(hx + 3.0, hy - 0.4, (20, 16, 26))
    s.px(hx + 2.4, hy - 0.4, SOUL)
    s.px(hx + 3.4, hy + 1.0, (40, 32, 40))
    for k in range(3):
        s.px(hx + 1.2 + k * 0.9, hy + 2.6, (60, 50, 50))
    s.glow.append((hx + 2.4, hy - 0.4, 1, SOUL))
    # near arm and a rusty blade
    s.newgroup()
    s.capsule(b.shN, b.elbowN, 0.9, 0.8, BONE)
    s.capsule(b.elbowN, b.handN, 0.8, 0.8, BONE)
    s.disc(b.handN, 1.1, BONE)
    s.newgroup()
    a = b.fore_angN + 1.25 + p.wpn
    tip = polar(b.handN, a, 10.5)
    base = polar(b.handN, a, 1.5)
    s.poly([polar(base, a + 1.57, 1.0), polar(polar(tip, a, -3), a + 1.57, 1.1), tip,
            polar(base, a - 1.57, 0.9)], RUST, bevel=0.8, normal=(-0.3, -0.3, 1))
    s.capsule(polar(base, a + 1.57, 2.0), polar(base, a - 1.57, 2.0), 0.6, 0.6, RUST)
    return s


# ---- the rat ---------------------------------------------------------------------

FUR = Mat('#6b5a58', n=5, ambient=0.28)
FUR_D = Mat('#4d3f44', n=5, ambient=0.26)
PINK = Mat('#c98a8a', n=4, ambient=0.35)


def rat(i, mode='idle'):
    """A rat as big as a dog, low and long, tail curling."""
    s = Sprite(W, H, K)
    t = i / 4 * 2 * math.pi
    run = mode == 'move'
    bob = math.sin(t * 2) * 0.6 if run else math.sin(t) * 0.25
    lunge = {0: 0, 1: -1.5, 2: 3.0, 3: 1.5}.get(i, 0) if mode == 'attack' else 0
    gy = 44.0
    cx = 21 + lunge
    body = (cx, gy - 5.2 + bob)
    # tail
    s.newgroup()
    pts = [(cx - 7, gy - 4.5 + bob)]
    for k in range(1, 7):
        pts.append((cx - 7 - k * 1.9, gy - 4.5 + math.sin(t + k * 0.9) * 1.2 + k * 0.2 + bob * 0.5))
    for a, b2 in zip(pts, pts[1:]):
        s.capsule(a, b2, 0.8 - 0.06 * len(pts), 0.5, PINK, bias=-0.05)
    # far legs
    for ph, x in ((0, -4.5), (math.pi, 3.5)):
        s.newgroup()
        sw = math.sin(t * 2 + ph + 0.8) * 2.2 if run else 0
        s.capsule((cx + x, gy - 4), (cx + x + sw, gy - 0.6), 1.1, 0.7, FUR_D, bias=-0.1)
    s.newgroup()
    s.ellipse(body, 8.0, 4.6, FUR, ang=-0.08)
    # fur ridges
    s.newgroup()
    for k in range(5):
        x = cx - 5 + k * 2.4
        s.capsule((x, body[1] - 4.0 + abs(k - 2) * 0.3), (x - 1.4, body[1] - 2.4), 0.5, 0.3, FUR_D)
    # head
    s.newgroup()
    hx, hy = cx + 7.5, gy - 6.0 + bob + (1.0 if mode == 'attack' and i == 2 else 0)
    s.ellipse((hx, hy), 4.0, 3.0, FUR, ang=0.25)
    s.newgroup()
    s.ellipse((hx + 3.2, hy + 1.2), 2.2, 1.4, FUR, ang=0.3)
    s.disc((hx + 5.0, hy + 1.6), 0.8, PINK)
    s.newgroup()
    s.ellipse((hx - 1.6, hy - 2.8), 1.6, 2.0, PINK, ang=-0.3)
    if mode == 'attack' and i == 2:
        s.newgroup()
        s.poly([(hx + 1.5, hy + 2.0), (hx + 5.5, hy + 2.4), (hx + 4.0, hy + 4.0)],
               Mat('#3a1a22', n=2), bevel=0.4)
        s.px(hx + 4.4, hy + 2.6, (240, 236, 220))
    s.px(hx + 1.0, hy - 0.4, (255, 60, 50))
    s.px(hx + 1.0, hy - 1.2, (60, 10, 14))
    # near legs
    for ph, x in ((math.pi, -5.0), (0, 4.0)):
        s.newgroup()
        sw = math.sin(t * 2 + ph) * 2.4 if run else 0
        s.capsule((cx + x, gy - 3.6), (cx + x + sw, gy - 0.5), 1.2, 0.8, FUR)
        s.ellipse((cx + x + sw + 0.8, gy - 0.4), 1.4, 0.6, PINK)
    return s


# ---- the wraith --------------------------------------------------------------------

SHROUD = Mat('#5a6a8a', n=6, ambient=0.3)
SHROUD_D = Mat('#3a4466', n=5, ambient=0.28)
WISP = (140, 230, 255)


def wraith(i, mode='idle'):
    """A hooded shroud that floats over the floor, its hem in tatters; it is
    drawn half see-through by the engine."""
    s = Sprite(W, H, K)
    t = i / 6 * 2 * math.pi
    fl = math.sin(t) * 1.5
    reach = {0: 0, 1: -1, 2: 3.5, 3: 2.5}.get(i, 0) if mode == 'attack' else 0
    cx = 21 + reach * 0.5
    top = 14 + fl
    hem_y = 38 + fl
    # trailing back part
    s.newgroup()
    back = [(cx - 1, top + 3), (cx - 8, top + 10), (cx - 10 - math.sin(t) * 1.5, hem_y - 2)]
    for k in range(5):
        x = cx - 10 + k * 4
        back.append((x, hem_y + (3.5 if k % 2 == 0 else 0.5) + math.sin(t + k) * 1.2))
    back += [(cx + 6, top + 12), (cx + 3, top + 4)]
    s.poly(back, SHROUD_D, bevel=2.0, bias=-0.05, curve=6.0, curve_axis=((cx - 2, top), (0, 1)))
    # the hood
    s.newgroup()
    s.poly([(cx - 5, top + 9), (cx - 3, top + 1), (cx + 1, top - 1.5), (cx + 5, top + 1),
            (cx + 7, top + 7), (cx + 6, top + 13), (cx - 1, top + 12)], SHROUD, bevel=2.6)
    s.newgroup()
    m = s.ellipse((cx + 3.4, top + 6.0), 2.8, 3.4, Mat('#000', contour=False, cols=[(10, 12, 22)]))
    s.px(cx + 3.2, top + 5.6, WISP)
    s.px(cx + 5.0, top + 5.8, WISP)
    s.glow.append((cx + 4, top + 6, 2, WISP))
    # the reaching arms: two thin sleeves ending in claws
    s.newgroup()
    a0 = (cx + 2, top + 13)
    a1 = (cx + 8 + reach, top + 16 + math.sin(t + 1) * 1.0)
    s.capsule(a0, a1, 1.9, 1.4, SHROUD)
    for k in (-0.6, 0.0, 0.6):
        s.capsule(a1, polar(a1, 1.2 + k, 2.8), 0.4, 0.3, Mat('#c8d8e8', n=3))
    return s


def anims_humanoid(fn):
    return {
        'idle': [fn(rig.idle(i)) for i in range(4)],
        'move': [fn(rig.walk(i)) for i in range(6)],
        'attack': [fn(rig.attack(i)) for i in range(5)],
        'hurt': [fn(rig.hurt(0))],
        'death': [fn(rig.death(i)) for i in range(6)],
    }


def anims_beast(fn, n_idle=4, n_move=4):
    return {
        'idle': [fn(i, 'idle') for i in range(n_idle)],
        'move': [fn(i, 'move') for i in range(n_move)],
        'attack': [fn(i, 'attack') for i in range(4)],
        'hurt': [fn(0, 'idle')],
        'death': [fn(0, 'idle')],
    }


if __name__ == '__main__':
    import sys
    from PIL import Image
    rows = []
    sk = anims_humanoid(skeleton)
    rows.append(sk['idle'][:2] + sk['move'][::2] + sk['attack'][1:4] + sk['death'][3:5])
    ra = anims_beast(rat)
    rows.append(ra['idle'][:2] + ra['move'] + ra['attack'][1:3])
    wr = anims_beast(wraith, 6, 6)
    rows.append(wr['idle'][::2] + wr['attack'][1:4])
    cols = max(len(r) for r in rows)
    im = Image.new('RGBA', (W * cols, H * len(rows)), (34, 30, 44, 255))
    for r, row in enumerate(rows):
        for c, f in enumerate(row):
            im.alpha_composite(px.to_image(f.render()), (c * W, r * H))
    im.resize((im.width * 4, im.height * 4), Image.NEAREST).save(
        sys.argv[1] if len(sys.argv) > 1 else '/tmp/monsters.png')
