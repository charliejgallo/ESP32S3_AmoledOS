"""
MAREJADA - the craft and the riders, from code.

    Blender -b -P tools/blender/skis.py            -> assets/models/*.npz

Three skis and a speedboat, three levels of detail each. The water line is
y = 0 and the nose looks along +z. Tag 1 is the handlebar (it turns).
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kit import Mesh, ball, box, interp, loft, save, tube  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'assets', 'models')

#        z     beam  keel   chineY railY  deckY
CLASSIC = [(-1.55, 0.50, -0.20, -0.10, 0.17, 0.16), (-1.0, 0.56, -0.25, -0.12, 0.18, 0.16), (-0.2, 0.58, -0.27, -0.11, 0.21, 0.17),
           (0.6, 0.53, -0.24, -0.05, 0.29, 0.22), (1.15, 0.41, -0.12, 0.07, 0.38, 0.33), (1.55, 0.23, 0.08, 0.20, 0.44, 0.44),
           (1.78, 0.05, 0.30, 0.34, 0.45, 0.47)]


def ski(q, kind):
    """q: 2 fine, 1 medium, 0 coarse"""
    M = Mesh()
    L, B, R = {'agil': (0.90, 0.90, 1.03), 'clasica': (1.0, 1.0, 1.0), 'potente': (1.10, 1.09, 0.98)}[kind]
    nz = (13, 8, 5)[2 - q]
    zs = np.linspace(0, 1, nz) ** 0.85 * 3.33 - 1.55
    st = interp(CLASSIC, zs)
    rings = []
    for z, (b, k, cy, ry, dy) in zip(zs, st):
        b *= B
        if q == 2:
            half = [(0, k), (b * 0.42, k + (cy - k) * 0.62), (b * 0.84, cy), (b * 0.97, cy + (ry - cy) * 0.45), (b * 1.0, ry - 0.035),
                    (b * 1.06, ry - 0.02), (b * 1.05, ry + 0.03), (b * 0.90, ry + 0.05), (b * 0.80, dy), (0, dy + 0.005)]
        elif q == 1:
            half = [(0, k), (b * 0.84, cy), (b * 1.0, ry - 0.03), (b * 1.05, ry + 0.03), (b * 0.82, dy + 0.02), (0, dy + 0.02)]
        else:
            half = [(0, k), (b * 0.86, cy), (b * 1.04, ry), (0, dy + 0.03)]
        ring = half + [(-x, y) for x, y in half[-2:0:-1]]
        rings.append([(x, y, z * L) for x, y in ring])
    n = len(half)

    def hull(k, i):
        i = min(i, 2 * (n - 1) - 1 - i)
        z = zs[k]
        if q == 2:
            # keel, bottom, side low, side high, rail, rail, lip, wall, floor
            if i <= 1:
                return 'paint3'
            if i == 2:
                return 'paint2' if z > -0.35 else 'paint1'
            if i == 3:
                return 'paint1'
            if i in (4, 5):
                return 'black'
            if i == 6:
                return 'paint1' if z > -1.2 else 'paint2'
            if i == 7:
                return 'paint3'
            return 'rubber' if z < 0.35 else 'paint1'
        if q == 1:
            return ('paint3', 'paint1', 'black', 'paint1', 'rubber' if z < 0.35 else 'paint1')[i]
        return ('paint3', 'paint1', 'paint1' if z > 0.2 else 'rubber')[i]
    loft(M, rings, hull, cap0=True)

    # the seat and the tail: a saddle on a painted base
    sk = [(-1.42, 0.17, 0.30, 0.02), (-1.15, 0.21, 0.52, 0.05), (-0.7, 0.20, 0.60, 0.07), (-0.25, 0.17, 0.62, 0.06), (0.12, 0.16, 0.70, 0.05), (0.32, 0.17, 0.80, 0.04)]
    zz = np.linspace(-1.42, 0.32, (9, 6, 4)[2 - q])
    rings = []
    for z, (w, h, r) in zip(zz, interp(sk, zz)):
        w *= B
        h = 0.16 + (h - 0.16) * R
        base = 0.15
        half = [(w * 1.38, base), (w * 1.10, base + (h - base) * 0.62), (w * 0.98, h - r)] + ([(w * 0.58, h)] if q else []) + [(0, h + 0.012)]
        rings.append([(x, y, z * L) for x, y in half + [(-x, y) for x, y in half[-2::-1]]])
    nh = len(half)

    def saddle(k, i):
        i = min(i, 2 * (nh - 1) - 1 - i)
        return 'paint1' if i == 0 else ('paint2' if i == 1 and q == 2 else 'seat')
    loft(M, rings, saddle, closed=False, cap0=True)

    # the cowl in front, with the steering column's hood
    ck = [(0.18, 0.21, 0.80), (0.42, 0.25, 0.93), (0.66, 0.27, 0.90), (0.95, 0.25, 0.74), (1.25, 0.18, 0.60), (1.52, 0.09, 0.51), (1.64, 0.03, 0.47)]
    zz = np.linspace(0.18, 1.64, (9, 6, 4)[2 - q])
    rings = []
    for z, (w, h) in zip(zz, interp(ck, zz)):
        w *= B
        base = 0.18 + max(0, z - 0.4) * 0.16
        half = [(w * 1.35, base), (w * 1.12, base + (h - base) * 0.60), (w * 0.72, h - 0.05)] + ([(w * 0.34, h)] if q else []) + [(0, h + 0.01)]
        rings.append([(x, y, z * L) for x, y in half + [(-x, y) for x, y in half[-2::-1]]])
    nh2 = len(half)

    def cowl(k, i):
        i = min(i, 2 * (nh2 - 1) - 1 - i)
        z = zz[k]
        if q == 2 and i >= 2 and 0.60 < z < 0.92:
            return 'glass'
        if i == 1:
            return 'paint2' if q else 'paint1'
        return 'paint1' if i != 0 else ('paint3' if z < 0.8 else 'paint1')
    loft(M, rings, cowl, closed=False, cap0=True, cap1=True)

    if q == 2:
        # intake grilles, mirrors, the jet, a step, sponsons
        for s in (-1, 1):
            tube(M, [(s * 0.27 * B, 0.80, 0.66 * L), (s * 0.40 * B, 0.90, 0.60 * L)], 0.018, 'black', 4)
            box(M, (s * 0.44 * B, 0.93, 0.59 * L), (0.15, 0.09, 0.07), 'paint1', taper=0.8)
            box(M, (s * 0.44 * B, 0.93, 0.552 * L), (0.12, 0.065, 0.01), 'glass')
            box(M, (s * 0.60 * B, -0.04, -0.75 * L), (0.07, 0.09, 0.95), 'black', taper=0.7)
        tube(M, [(0, -0.05, -1.50 * L), (0, -0.05, -1.74 * L)], [0.11, 0.085], 'metal', 8, caps=False)
        tube(M, [(0, -0.05, -1.72 * L), (0, -0.05, -1.52 * L)], [0.075, 0.07], 'black', 8)
        box(M, (0, 0.10, -1.60 * L), (0.62 * B, 0.05, 0.14), 'rubber')
        tube(M, [(-0.17, 0.36, -1.36 * L), (-0.15, 0.50, -1.47 * L), (0.15, 0.50, -1.47 * L), (0.17, 0.36, -1.36 * L)], 0.02, 'black', 5)
        box(M, (0, 0.33, -1.435 * L), (0.24, 0.06, 0.02), 'red')
    if kind == 'potente' and q:
        # a rear wing of the seat
        box(M, (0, 0.70, -1.30 * L), (0.62, 0.035, 0.22), 'paint2')
        for s in (-1, 1):
            box(M, (s * 0.20, 0.58, -1.27 * L), (0.03, 0.24, 0.14), 'paint3')
    # the bar
    n = (6, 4, 3)[2 - q]
    y, z = 1.02, 0.36 * L
    tube(M, [(-0.40, y + 0.01, z - 0.10), (-0.20, y + 0.02, z), (0.20, y + 0.02, z), (0.40, y + 0.01, z - 0.10)], 0.022, 'black', n, tag=1)
    if q == 2:
        box(M, (0, y + 0.03, z), (0.20, 0.07, 0.10), 'paint3', tag=1, taper=0.7)
        for s in (-1, 1):
            tube(M, [(s * 0.27, y + 0.015, z - 0.035), (s * 0.41, y + 0.01, z - 0.105)], 0.030, 'rubber', 6, tag=1)
    tube(M, [(0, 0.80, z + 0.10), (0, y, z)], 0.05, 'black', n)
    return M


def boat(q):
    """the speedboat: 4.6 m, a console, an outboard"""
    M = Mesh()
    K = [(-2.1, 0.86, -0.22, -0.08, 0.42, 0.10), (-1.0, 0.92, -0.30, -0.08, 0.45, 0.10), (0.3, 0.90, -0.32, -0.02, 0.52, 0.12),
         (1.3, 0.68, -0.20, 0.12, 0.62, 0.30), (2.0, 0.36, 0.06, 0.34, 0.70, 0.52), (2.45, 0.04, 0.45, 0.55, 0.74, 0.72)]
    nz = (13, 8, 5)[2 - q]
    zs = np.linspace(-2.1, 2.45, nz)
    rings = []
    for z, (b, k, cy, ry, dy) in zip(zs, interp(K, zs)):
        inner = dy if z < 0.75 else ry + 0.02
        if q == 2:
            half = [(0, k), (b * 0.45, k + (cy - k) * 0.6), (b * 0.86, cy), (b * 0.95, cy + (ry - cy) * 0.5), (b, ry - 0.05), (b * 1.03, ry), (b * 0.90, ry + 0.03), (b * 0.80, inner), (0, inner + 0.01)]
        else:
            half = [(0, k), (b * 0.86, cy), (b * 1.02, ry), (b * 0.86, ry + 0.02), (b * 0.78, inner), (0, inner)]
        rings.append([(x, y, z) for x, y in half + [(-x, y) for x, y in half[-2:0:-1]]])
    n = len(half)

    def m(k, i):
        i = min(i, 2 * (n - 1) - 1 - i)
        if q == 2:
            return ('paint3', 'paint3', 'paint2', 'paint1', 'black', 'paint1', 'cream', 'woodl' if zs[k] < 0.7 else 'paint1')[i]
        return ('paint3', 'paint1', 'black', 'cream', 'woodl' if zs[k] < 0.7 else 'paint1')[i]
    loft(M, rings, m, cap0=True)
    # console and windscreen, seats
    box(M, (0, 0.42, 0.42), (0.66, 0.62, 0.36), 'paint1', taper=0.86)
    if q:
        M.add([(-0.62, 0.55, 0.72), (0.62, 0.55, 0.72), (0.50, 0.98, 0.42), (-0.50, 0.98, 0.42)], [(0, 3, 2, 1), (0, 1, 2, 3)], 'glass')
        box(M, (0, 0.33, -0.42), (0.56, 0.40, 0.42), 'cream')
        box(M, (0, 0.62, -0.64), (0.56, 0.44, 0.10), 'paint1')
        box(M, (0, 0.30, -1.50), (1.30, 0.34, 0.46), 'cream')
    # the outboard
    box(M, (0, 0.62, -2.28), (0.40, 0.44, 0.52), 'paint3', taper=0.8, top='paint2')
    box(M, (0, 0.12, -2.26), (0.16, 0.72, 0.28), 'metal')
    if q == 2:
        tube(M, [(-0.80, 0.50, -1.9), (-0.88, 0.80, -1.7), (-0.92, 0.80, -0.6), (-0.90, 0.54, -0.3)], 0.02, 'metal', 4)
        tube(M, [(0.80, 0.50, -1.9), (0.88, 0.80, -1.7), (0.92, 0.80, -0.6), (0.90, 0.54, -0.3)], 0.02, 'metal', 4)
    # the wheel
    a = np.linspace(0, 2 * np.pi, (13, 9, 5)[2 - q])[:-1]
    ring = [(0.17 * np.cos(t), 0.80 + 0.15 * np.sin(t), 0.20 + 0.06 * np.sin(t)) for t in a]
    for i in range(len(ring)):
        tube(M, [ring[i], ring[(i + 1) % len(ring)]], 0.018, 'black', 3, caps=False, tag=1)
    return M


# --------------------------------------------------------------------------
# The rider: every pose has the same vertices, so the watch mixes them
# --------------------------------------------------------------------------

def limb(M, P, R, mat, n, tag=0):
    tube(M, P, R, mat, n, up=(1, 0, 0), tag=tag)


def rider(q, J):
    """J: joints. pelvis, chest, neck, head, tilt of the head, (l, r) of
    shoulder, elbow, hand, hip, knee, ankle, toe"""
    M = Mesh()
    n = (10, 7, 5)[2 - q]
    p, c, nk = map(np.array, (J['pelvis'], J['chest'], J['neck']))
    ax = c - p
    side = np.array(J.get('side', (1.0, 0, 0)))
    # the torso, in ellipses, the vest over it
    st = [(-0.10, 0.15, 0.13, 'suit1'), (0.04, 0.19, 0.15, 'suit1'), (0.22, 0.185, 0.145, 'suit1'), (0.24, 0.205, 0.165, 'suit2'),
          (0.55, 0.215, 0.175, 'suit2'), (0.85, 0.225, 0.17, 'suit2'), (1.08, 0.20, 0.14, 'suit2'), (1.22, 0.10, 0.10, 'suit2')]
    if q == 0:
        st = [st[0], st[1], st[3], st[5], st[7]]
    d = ax / np.linalg.norm(ax)
    fwd = np.cross(side, d)
    fwd /= np.linalg.norm(fwd)
    a = np.arange(n) * 2 * np.pi / n + np.pi / n
    rings = []
    for t, rx, ry, _ in st:
        # the back bends towards the neck
        o = p + ax * min(t, 1.0) + (nk - c) * max(0, t - 1.0) * 2.0
        rings.append(o + np.outer(np.cos(a) * rx, side) + np.outer(np.sin(a) * ry, fwd))

    def tm(k, i):
        m = st[k][3]
        # the straps: a dark band across the vest
        if q == 2 and k == 4:
            return 'suit2'
        if q and k == 3:
            return 'black' if q == 2 and i in (1, 2, 6, 7) else m
        return m
    loft(M, rings, tm, cap0=True, cap1=True, flip=True)
    if q == 2:
        limb(M, [nk - d * 0.05, np.array(J['head']) - d * 0.05], [0.062, 0.058], 'suit1', 6)
    # the helmet: a shell, a visor in front, a stripe over it
    h = np.array(J['head'])
    hf = np.array(J['look'], float)
    hf /= np.linalg.norm(hf)
    hs = np.cross((0, 1, 0), hf) + side * 0.6
    hs /= np.linalg.norm(hs)
    hu = np.cross(hf, hs)
    k = (6, 4, 3)[2 - q]
    nn = (12, 8, 5)[2 - q]
    lat = np.linspace(-1.25, np.pi / 2 - 0.03, k + 1)
    aa = np.arange(nn) * 2 * np.pi / nn + np.pi / nn
    rings = []
    for t in lat:
        r = np.cos(t)
        rings.append(h + np.outer(np.cos(aa) * r * 0.135, hs) + np.sin(t) * 0.150 * hu + np.outer(np.sin(aa) * r * 0.165, hf))

    def hm(kk, i):
        an = (aa[i] + np.pi / nn) % (2 * np.pi)
        front = np.sin(an)
        t = (kk + 0.5) / k
        if front > 0.45 and 0.35 < t < 0.72:
            return 'visor'
        if q == 2 and abs(np.cos(an)) < 0.30 and t > 0.5:
            return 'trim'
        if q and t < 0.34:
            return 'trim' if front < 0 else 'helmet'
        return 'helmet'
    loft(M, rings, hm, cap0=True, cap1=True, flip=True)
    na = (7, 5, 4)[2 - q]
    for s in (0, 1):
        sh, el, ha = (np.array(J[x][s]) for x in ('shoulder', 'elbow', 'hand'))
        if q:
            limb(M, [sh, sh + (el - sh) * 0.35, el], [0.070, 0.062, 0.048], 'suit1', na)
            limb(M, [el, el + (ha - el) * 0.4, ha], [0.050, 0.048, 0.035], 'suit1', na)
            limb(M, [ha - (ha - el) * 0.10, ha + (ha - el) * 0.14], [0.044, 0.048], 'black', na)
        else:
            limb(M, [sh, el, ha], [0.068, 0.050, 0.042], 'suit1', na)
        hi, kn, an, to = (np.array(J[x][s]) for x in ('hip', 'knee', 'ankle', 'toe'))
        if q:
            limb(M, [hi, hi + (kn - hi) * 0.4, kn], [0.095, 0.088, 0.064], 'suit1', na)
            limb(M, [kn, kn + (an - kn) * 0.35, an], [0.064, 0.060, 0.042], 'suit1' if q < 2 else 'suit1', na)
            limb(M, [an + (0, 0.05, 0), an - (0, 0.03, 0)], [0.050, 0.052], 'black', na)
            limb(M, [an - (0, 0.035, 0.05), to], [(0.048, 0.040), (0.045, 0.026)], 'black', na)
        else:
            limb(M, [hi, kn, an], [0.09, 0.064, 0.05], 'suit1', na)
    return M


def joints(lean=0.0, stand=0.0, tuck=0.0, steer=0.0):
    """on the ski's seat; lean > 0 to the right, steer > 0 turns right"""
    mir = lambda x, y, z: [(-x, y, z), (x, y, z)]
    J = {}
    px, cx = lean * 0.20, lean * 0.40
    py = 0.78 + stand * 0.34 - abs(lean) * 0.05
    J['pelvis'] = (px, py, -0.52 + stand * 0.10 - tuck * 0.10)
    cy = 1.21 + stand * 0.34 - tuck * 0.17 - abs(lean) * 0.07
    cz = -0.20 + stand * 0.12 + tuck * 0.07
    J['chest'] = (cx, cy, cz)
    J['neck'] = (cx * 1.12, cy + 0.12 - tuck * 0.03, cz + 0.085)
    J['head'] = (cx * 1.12 - lean * 0.02, cy + 0.27 - tuck * 0.05, cz + 0.17)
    J['look'] = (steer * 0.35, -0.06 - tuck * 0.05, 1.0)
    d = np.array(J['chest']) - np.array(J['pelvis'])
    s = np.array([1.0, -lean * 0.42, 0.0])
    s = s / np.linalg.norm(s)
    J['side'] = tuple(s)
    c = np.array(J['chest'])
    J['shoulder'] = [tuple(c - s * 0.225 + d * 0.06), tuple(c + s * 0.225 + d * 0.06)]
    st = steer * 0.38
    hand = []
    for k in (-1, 1):
        x, z = k * 0.35, -0.075
        hand.append((x * np.cos(st) + z * np.sin(st), 1.045, 0.36 - x * np.sin(st) + z * np.cos(st)))
    J['hand'] = hand
    el = []
    for k, sgn in ((0, -1), (1, 1)):
        a, b = np.array(J['shoulder'][k]), np.array(hand[k])
        m = (a + b) / 2
        reach = np.linalg.norm(b - a)
        out = np.sqrt(max(0.0, 0.31 ** 2 - (reach / 2) ** 2))
        el.append(tuple(m + np.array([sgn * 0.75, -0.62, -0.1]) * out))
    J['elbow'] = el
    p = np.array(J['pelvis'])
    J['hip'] = [tuple(p + s * k * 0.105 + (0, -0.02, 0.02)) for k in (-1, 1)]
    J['ankle'] = mir(0.37, 0.27, -0.32)
    J['toe'] = mir(0.38, 0.215, -0.06)
    kn = []
    for k, sgn in ((0, -1), (1, 1)):
        a, b = np.array(J['hip'][k]), np.array(J['ankle'][k])
        m = (a + b) / 2
        reach = np.linalg.norm(b - a)
        out = np.sqrt(max(0.0, 0.42 ** 2 - (reach / 2) ** 2))
        kn.append(tuple(m + np.array([sgn * 0.30, 0.42, 0.85]) * out))
    J['knee'] = kn
    return J


POSES = [dict(), dict(lean=-1, steer=-1), dict(lean=1, steer=1), dict(stand=1), dict(tuck=1)]

if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    want = [a for a in sys.argv[sys.argv.index('--') + 1:]] if '--' in sys.argv else []
    for kind in ('agil', 'clasica', 'potente'):
        for q in (2, 1, 0):
            if want and kind not in want:
                continue
            save(os.path.join(OUT, 'ski_%s_%d.npz' % (kind, 2 - q)), ski(q, kind), ao_with=rider(1, joints()))
    for q in (2, 1, 0):
        if want and 'lancha' not in want:
            continue
        save(os.path.join(OUT, 'lancha_%d.npz' % (2 - q)), boat(q))
    for q in (2, 1, 0):
        if want and 'rider' not in want:
            continue
        P = [rider(q, joints(**k)) for k in POSES]
        save(os.path.join(OUT, 'rider_%d.npz' % (2 - q)), P[0], angle=75, poses=[x.arrays()[0] for x in P], ao_with=ski(1, 'clasica'))
