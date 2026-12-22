"""
MAREJADA - what stands and floats around the course, from code.

    Blender -b -P tools/blender/props.py [-- name...]   -> assets/models/p_*.npz

y = 0 is the ground of what stands on land and the water line of what
floats. Two levels of detail: p_<name>_0 and p_<name>_1.
Tag 2: a wing (it flaps). Tag 3: turns (the lighthouse's lamp, the radar).
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kit import Mesh, ball, box, interp, loft, save, tube  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'assets', 'models')
rng = np.random.default_rng(12)


def ring(n, rx, rz, y, cx=0, cz=0, ph=0.0):
    a = np.arange(n) * 2 * np.pi / n + ph
    return np.stack([np.cos(a) * rx + cx, np.full(n, float(y)), np.sin(a) * rz + cz], 1)


def lathe(M, prof, mat, n=8, cx=0, cz=0, cap0=False, cap1=True, tag=0):
    """prof: (radius, height) from the bottom up; mat: name or f(k, i)"""
    loft(M, [ring(n, r, r, y, cx, cz, np.pi / n) for r, y in prof], mat, cap0=cap0, cap1=cap1, tag=tag)


def gable(M, c, s, h, mat, wall, over=0.35, yaw=0.0):
    """a two-slope roof over a box of size s = (x, z) at height c[1]; the ridge along z"""
    x, z = s[0] / 2 + over, s[1] / 2 + over
    v = np.array([[-x, -over * 0.5, -z], [0, h, -z], [x, -over * 0.5, -z], [-x, -over * 0.5, z], [0, h, z], [x, -over * 0.5, z],
                  [-s[0] / 2, 0, -s[1] / 2], [0, h * 0.93, -s[1] / 2], [s[0] / 2, 0, -s[1] / 2],
                  [-s[0] / 2, 0, s[1] / 2], [0, h * 0.93, s[1] / 2], [s[0] / 2, 0, s[1] / 2]])
    q, w = math.cos(yaw), math.sin(yaw)
    v = np.stack([v[:, 0] * q + v[:, 2] * w, v[:, 1], -v[:, 0] * w + v[:, 2] * q], 1) + np.asarray(c, float)
    up = lambda f: f if np.cross(v[f[1]] - v[f[0]], v[f[2]] - v[f[0]])[1] > 0 else f[::-1]
    f = [up((0, 1, 4, 3)), up((1, 2, 5, 4))]
    mid = np.asarray(c, float)
    for t in ((6, 7, 8), (9, 10, 11)):
        n = np.cross(v[t[1]] - v[t[0]], v[t[2]] - v[t[0]])
        f.append(t if n @ (v[list(t)].mean(0) - mid) > 0 else t[::-1])
    # the underside, so that it is not see-through from the water
    f += [f[0][::-1], f[1][::-1]]
    M.add(v, f, [mat, mat, wall, wall, 'woodd', 'woodd'])


def hull(M, keys, side, deck, bottom='hullred', n=7, nz=9, stripe=None):
    """keys: (z, half beam at deck, deck height, half beam at the water, keel depth)"""
    K = np.asarray(keys, float)
    zs = np.linspace(K[0, 0], K[-1, 0], nz)
    st = interp(K, zs)
    rings = []
    for z, (b, h, w, k) in zip(zs, st):
        half = [(0, -k), (w * 0.8, -k * 0.55), (w, 0.02), (w * 0.35 + b * 0.65, h * 0.62), (b, h), (b * 0.9, h), (b * 0.88, h - 0.14 * min(1, h))]
        half.append((0, h - 0.12 * min(1, h)))
        rings.append([(x, y, z) for x, y in half + [(-x, y) for x, y in half[-2:0:-1]]])
    m = [bottom, bottom, side, stripe or side, 'white', side, deck]

    def f(k, i):
        i = min(i, 13 - i)
        return m[i]
    loft(M, rings, f, cap0=True, cap1=True)
    return zs, st


# ---- things ----

def buoy(q, col):
    M = Mesh()
    n = 10 if q else 6
    lathe(M, [(0.55, -0.35), (0.92, 0.0), (0.92, 0.38), (0.62, 0.62), (0.52, 1.05), (0.40, 1.60), (0.10, 1.72)] if q else [(0.8, -0.2), (0.92, 0.35), (0.40, 1.60)],
          (lambda k, i: ['black', col, col, 'white', col, col][k]) if q else (lambda k, i: ['black', col][k]), n)
    if q:
        tube(M, [(0, 1.7, 0), (0, 2.35, 0)], 0.035, 'black', 4)
        ball(M, (0, 2.42, 0), 0.13, 'lamp', 6, 4)
        for i in range(4):
            a = i * np.pi / 2 + 0.4
            box(M, (0.93 * math.cos(a), 0.18, 0.93 * math.sin(a)), (0.10, 0.10, 0.22), 'black', yaw=-a)
    return M


def mark(q):
    """a small white float, for the lines between buoys"""
    M = Mesh()
    ball(M, (0, 0.1, 0), (0.34, 0.30, 0.34), lambda t, i: 'orange' if t > 0.5 else 'white', 8 if q else 5, 4 if q else 3)
    return M


def arch(q):
    """the inflatable arch of the start: 26 m clear between two floats"""
    M = Mesh()
    k = 17 if q else 9
    t = np.linspace(0, np.pi, k)
    P = [(-13.5 * math.copysign(abs(math.cos(a)) ** 0.62, math.cos(a)), 0.2 + 8.2 * math.sin(a) ** 0.62, 0) for a in t]
    n = 8 if q else 5
    M2 = Mesh()
    rings = []
    P = np.array(P)
    for j in range(k):
        d = P[min(j + 1, k - 1)] - P[max(j - 1, 0)]
        d /= np.linalg.norm(d)
        o = np.array([-d[1], d[0], 0])
        a = np.arange(n) * 2 * np.pi / n + np.pi / n
        rings.append(P[j] + np.outer(np.cos(a) * 0.72, o) + np.outer(np.sin(a) * 0.72, (0, 0, 1)))
    loft(M2, rings, lambda j, i: 'orange' if (j // (2 if q else 1)) % 2 else 'white', cap0=True, cap1=True)
    M.join(M2)
    for s in (-1, 1):
        lathe(M, [(1.5, -0.3), (1.75, 0.1), (1.5, 0.5)], 'dgrey', 10 if q else 6, cx=s * 13.5)
    # the banner: a chequered board under the crown
    nx, ny = (16, 2) if q else (8, 1)
    for i in range(nx):
        for j in range(ny):
            w, h = 14.0 / nx, 1.5 / ny
            for z in (-0.06, 0.06):
                x, y = -7 + i * w, 5.7 + j * h
                v = [(x, y, z), (x + w, y, z), (x + w, y + h, z), (x, y + h, z)]
                M.add(v, [(0, 1, 2, 3) if z > 0 else (3, 2, 1, 0)], 'black' if (i + j) % 2 else 'white')
    for x in (-6.9, 0, 6.9):
        tube(M, [(x, 7.2, 0), (x, 8.0, 0)], 0.04, 'black', 4, caps=False)
    return M


def ramp(q):
    M = Mesh()
    w, l, h = 3.2, 9.0, 1.9
    v = [(-w, -0.4, -l / 2), (w, -0.4, -l / 2), (w, -0.10, -l / 2), (-w, -0.10, -l / 2),
         (-w, -0.4, l / 2), (w, -0.4, l / 2), (w, h, l / 2), (-w, h, l / 2)]
    M.add(v, [(0, 1, 5, 4)][::-1] + [(1, 2, 6, 5), (0, 4, 7, 3), (4, 5, 6, 7)], ['black', 'orange', 'orange', 'dgrey'])
    n = 8 if q else 3
    for i in range(n):
        a, b = i / n, (i + 1) / n
        y = lambda t: -0.10 + (h + 0.10) * t
        z = lambda t: -l / 2 + l * t
        M.add([(-w, y(a), z(a)), (w, y(a), z(a)), (w, y(b), z(b)), (-w, y(b), z(b))], [(0, 3, 2, 1)], 'yellow' if i % 2 else 'white')
        if q and i in (2, 4, 6):
            for s in (-1, 1):       # the arrow
                M.add([(0, y(b) + 0.03, z(b)), (s * 1.5, y(a) + 0.03, z(a)), (s * 0.8, y(a) + 0.03, z(a)), (0, (y(a) + y(b)) / 2 + 0.03, (z(a) + z(b)) / 2)],
                      [(0, 1, 2, 3) if s > 0 else (3, 2, 1, 0)], 'red')
    return M


def dock(q):
    """8 m of dock along z, its deck at 1.15 m"""
    M = Mesh()
    if q:
        for i in range(10):
            z = -4 + 0.4 + i * 0.8
            box(M, (0, 1.10, z), (2.6, 0.10, 0.74), ['wood', 'woodl', 'wood', 'woodd'][i * 7 % 4], bottom=False)
        for s in (-1, 1):
            box(M, (s * 1.0, 0.96, 0), (0.16, 0.18, 8.0), 'woodd')
        for z in (-3.5, 0.5):
            for s in (-1, 1):
                tube(M, [(s * 1.32, -2.5, z), (s * 1.32, 1.85, z)], 0.14, 'woodd', 6)
    else:
        box(M, (0, 1.05, 0), (2.6, 0.2, 8.0), 'wood')
        for z in (-3.5, 0.5):
            for s in (-1, 1):
                box(M, (s * 1.32, 0.0, z), (0.24, 3.6, 0.24), 'woodd', bottom=False)
    return M


def hut(q):
    M = Mesh()
    for x in (-1.9, 1.9):
        for z in (-1.9, 1.9):
            tube(M, [(x, -1.5, z), (x, 3.0, z)], 0.11, 'woodd', 6 if q else 3, caps=False)
    box(M, (0, 0.75, 0), (4.6, 0.16, 5.4), 'wood')
    box(M, (0, 1.85, -0.5), (3.7, 2.1, 3.2), 'woodl', bottom=False)
    box(M, (0, 1.65, 1.12), (0.95, 1.7, 0.06), 'woodd', bottom=False)
    if q:
        for s in (-1, 1):
            box(M, (s * 1.86, 2.0, -0.5), (0.06, 0.8, 1.2), 'navy', bottom=False)
            box(M, (s * 2.2, 1.35, 1.7), (0.07, 0.07, 1.9), 'woodd')
    n = 10 if q else 6
    pr = [(3.6, 2.55), (2.5, 3.35), (1.2, 4.25), (0.12, 5.0)] if q else [(3.5, 2.6), (0.12, 5.0)]
    lathe(M, pr, 'thatch', n)
    lathe(M, [(0.2, 2.9), (3.55, 2.56)], 'woodd', n, cap1=False)
    return M


def house(q, wall, roof):
    M = Mesh()
    box(M, (0, 1.2, 0), (6.0, 5.4, 8.0), wall, bottom=False)
    gable(M, (0, 3.9, 0), (6.0, 8.0), 2.1, roof, wall)
    if q:
        for z in (-2.4, 0, 2.4):
            for s in (-1, 1):
                box(M, (s * 3.02, 2.2, z), (0.06, 1.25, 0.95), 'blue' if wall != 'cream' else 'green', bottom=False)
        for s in (-1, 1):
            box(M, (-1.5, 2.2, s * 4.02), (1.0, 1.25, 0.06), 'glass', bottom=False)
            box(M, (1.4, 1.2, s * 4.02), (1.1, 2.2, 0.06), 'woodd', bottom=False)
        box(M, (1.6, 5.4, 1.8), (0.7, 1.6, 0.7), 'stone', bottom=False)
    return M


def cabin(q):
    M = Mesh()
    n = 6 if q else 1
    for i in range(n):
        h = 2.6 / n
        box(M, (0, -0.1 + h * (i + 0.5), 0), (5.0 + (i % 2) * 0.12, h * 0.96, 6.4 + (i % 2) * 0.12), 'woodd' if i % 2 else 'wood', bottom=False)
    box(M, (0, -1.0, 0), (5.2, 1.9, 6.6), 'stone', bottom=False)
    gable(M, (0, 2.45, 0), (5.0, 6.4), 2.6, 'red', 'wood', over=0.6)
    if q:
        for s in (-1, 1):
            box(M, (-1.2, 1.4, s * 3.27), (0.9, 0.9, 0.06), 'lamp', bottom=False)
            box(M, (1.1, 1.0, s * 3.27), (0.95, 1.9, 0.06), 'red', bottom=False)
            box(M, (s * 2.57, 1.4, 0.6), (0.06, 0.9, 1.1), 'lamp', bottom=False)
        box(M, (1.4, 4.2, -1.5), (0.8, 2.2, 0.8), 'stone', bottom=False)
    return M


def warehouse(q):
    M = Mesh()
    for i in range(2):
        x = -7.2 + i * 14.4
        box(M, (x, 3.0, 0), (14, 8.0, 24), 'roof' if i else 'lgrey', bottom=False)
        gable(M, (x, 7.0, 0), (14, 24), 2.6, 'dgrey' if i else 'grey', 'stone', over=0.3)
        if q:
            for s in (-1, 1):
                box(M, (x, 2.2, s * 12.03), (5.0, 5.0, 0.08), 'dgrey', bottom=False)
                for k in (-4.6, 4.6):
                    box(M, (x + k, 5.4, s * 12.03), (2.0, 1.0, 0.08), 'glass', bottom=False)
            for z in range(-9, 10, 6):
                for s in (-1, 1):
                    box(M, (x + s * 7.03, 5.2, z), (0.08, 1.2, 2.6), 'glass', bottom=False)
    return M


def containers(q):
    M = Mesh()
    if not q:
        # far away: a block a colour
        for x, y, z, h, c in ((-1.35, 2.6, -6.4, 5.2, 'cont1'), (1.35, 3.9, -6.4, 7.8, 'cont2'), (-1.35, 3.9, 0, 7.8, 'cont4'), (1.35, 2.6, 0, 5.2, 'cont1'), (0, 2.6, 6.4, 5.2, 'cont3')):
            box(M, (x, y, z), (2.6 if x else 5.2, h, 6.2), c, bottom=False)
        return M
    cs = ['cont1', 'cont2', 'cont3', 'cont4']
    r = np.random.default_rng(3)
    for i in range(2):
        for j in range(3):
            for k in range(3 if (i + j) % 2 else 2):
                c = cs[r.integers(0, 4)]
                x, y, z = -1.35 + i * 2.7, 1.3 + k * 2.6, -6.4 + j * 6.4
                box(M, (x, y, z), (2.44, 2.56, 6.1), c, bottom=False)
                if q and j != 1:
                    s = -1 if j == 0 else 1
                    for e in (-0.6, 0.6):
                        box(M, (x + e, y, z + s * 3.06), (0.10, 2.2, 0.06), 'lgrey', bottom=False)
    return M


def crane(q):
    """a harbour gantry: its arm reaches over +x"""
    M = Mesh()
    n = 4
    for z in (-5, 5):
        for x in (-5.5, 5.5):
            tube(M, [(x, 0, z), (x * 0.92, 21, z)], 0.55, 'cont4', n)
        tube(M, [(-5.2, 9, z), (5.2, 9, z)], 0.4, 'cont4', n)
        tube(M, [(-5.2, 9.5, z), (5.0, 20, z)], 0.28, 'cont4', n)
        tube(M, [(-14, 21.5, z * 0.45), (30, 21.5, z * 0.45)], 0.55, 'cont4', n)
    for x in (-5.2, 5.2):
        tube(M, [(x, 9, -5), (x, 9, 5)], 0.4, 'cont4', n)
        tube(M, [(x, 21, -5), (x, 21, 5)], 0.45, 'cont4', n)
    tube(M, [(0, 21, 0), (-2, 32, 0)], 0.55, 'cont4', n)
    for x in (28, 14, -13):
        tube(M, [(-2, 32, 0), (x, 21.8, 0)], 0.10, 'dgrey', 3, caps=False)
    box(M, (-8.5, 23.6, 0), (6.5, 3.4, 5.0), 'white')
    box(M, (13, 20.0, 1.4), (2.2, 2.2, 2.0), 'glass')
    if q:
        for x in (15, 17):
            tube(M, [(x, 21, 0), (x, 11.5, 0)], 0.06, 'black', 3, caps=False)
        box(M, (16, 10.2, 0), (2.44, 2.56, 6.1), 'cont2')
        for x in range(-12, 30, 6):
            tube(M, [(x, 21.5, -2.2), (x, 21.5, 2.2)], 0.22, 'cont4', 3)
    return M


def lighthouse(q):
    M = Mesh()
    n = 12 if q else 7
    P = [(3.2, -2.0), (3.0, 1.0), (2.75, 5.0), (2.5, 9.0), (2.25, 13.0), (2.05, 17.0)]
    lathe(M, P, lambda k, i: 'stone' if k == 0 else ('red' if k % 2 else 'white'), n)
    lathe(M, [(2.0, 17.0), (2.8, 17.3), (2.8, 17.55)], 'dgrey', n)
    lathe(M, [(1.35, 17.5), (1.35, 20.0)], lambda k, i: 'lamp' if i % 2 else 'glass', n)
    lathe(M, [(1.75, 20.0), (1.1, 21.0), (0.1, 21.7)], 'red', n)
    if q:
        tube(M, [(0, 21.6, 0), (0, 23.2, 0)], 0.06, 'black', 4)
        for i in range(n):
            a = i * 2 * np.pi / n
            tube(M, [(2.7 * math.cos(a), 17.5, 2.7 * math.sin(a)), (2.7 * math.cos(a), 18.6, 2.7 * math.sin(a))], 0.05, 'white', 3, caps=False)
        lathe(M, [(2.72, 18.55), (2.72, 18.65)], 'white', n, cap1=False)
        box(M, (0, 1.6, 3.0), (1.1, 2.3, 0.5), 'woodd', bottom=False)
    box(M, (5.5, 0.9, 0), (5.0, 4.2, 5.0), 'white', bottom=False)
    gable(M, (5.5, 3.0, 0), (5.0, 5.0), 1.6, 'roof', 'white')
    return M


def sail(M, pts, mat, belly=0.35, n=4):
    """a triangular sail: tack, clew, head; two-sided, with a belly to +x"""
    a, b, c = (np.array(p, float) for p in pts)
    g = {}
    v = []
    for i in range(n + 1):
        for j in range(n + 1 - i):
            s, t = i / n, j / n
            p = a + (b - a) * s + (c - a) * t
            w = 27 * s * t * (1 - s - t) + 2.0 * s * (1 - s - t) * 0.6 + 0.6 * t * (1 - s - t)
            g[i, j] = len(v)
            v.append(p + np.array([belly * w, 0, 0]))
    f = []
    for i in range(n):
        for j in range(n - i):
            f.append((g[i, j], g[i + 1, j], g[i, j + 1]))
            if j < n - i - 1:
                f.append((g[i + 1, j], g[i + 1, j + 1], g[i, j + 1]))
    v2 = [p + np.array([0.02, 0, 0]) for p in v]
    M.add(v, f, mat)
    M.add(v2, [q[::-1] for q in f], mat)


def sailboat(q):
    M = Mesh()
    hull(M, [(-4.4, 1.15, 0.95, 0.85, 0.15), (-2.0, 1.50, 0.90, 1.25, 0.55), (0.5, 1.50, 0.95, 1.20, 0.7), (3.0, 0.90, 1.12, 0.60, 0.45), (5.0, 0.06, 1.38, 0.03, 0.05)],
         'white', 'woodl', nz=9 if q else 5, stripe='navy')
    n = 6 if q else 4
    P = [(-1.6, 0.8), (-1.3, 1.35), (1.4, 1.30), (2.4, 0.95)]
    loft(M, [[(-0.85, 0.75, z), (-0.7, h, z), (0.7, h, z), (0.85, 0.75, z)] for z, h in P], lambda k, i: 'glass' if i in (0, 2) and k == 1 else 'white', cap0=True, cap1=True)
    tube(M, [(0, 0.9, 0.9), (0, 12.2, 0.8)], 0.075, 'lgrey', n)
    tube(M, [(0, 1.95, 0.85), (0.35, 1.95, -3.9)], 0.06, 'lgrey', n)
    k = 5 if q else 2
    sail(M, [(0, 2.1, 0.75), (0.35, 2.1, -3.8), (0, 11.8, 0.72)], 'sail', 0.5, k)
    sail(M, [(0, 1.5, 4.8), (0.8, 1.6, 0.6), (0, 10.4, 0.95)], 'sailc', 0.55, k)
    if q:
        for s in (-1, 1):
            tube(M, [(0, 11.9, 0.8), (s * 1.4, 1.0, 0.4)], 0.018, 'black', 3, caps=False)
        tube(M, [(0, 11.9, 0.8), (0, 1.0, -4.3)], 0.018, 'black', 3, caps=False)
    return M


def fishing(q):
    M = Mesh()
    hull(M, [(-5.2, 1.65, 1.15, 1.45, 0.3), (-2.5, 2.05, 1.05, 1.85, 0.7), (1.0, 2.05, 1.30, 1.75, 0.8), (3.8, 1.35, 1.95, 0.85, 0.6), (6.0, 0.10, 2.65, 0.05, 0.1)],
         'teal', 'wood', nz=9 if q else 5, stripe='white')
    box(M, (0, 2.35, 1.4), (2.3, 2.5, 2.4), 'white', taper=0.93, bottom=False)
    box(M, (0, 3.68, 1.35), (2.7, 0.14, 2.9), 'red')
    for s in (-1, 1):
        box(M, (s * 1.12, 2.75, 1.4), (0.08, 0.75, 1.7), 'glass', bottom=False)
    box(M, (0, 2.75, 2.58), (1.9, 0.75, 0.08), 'glass', bottom=False)
    tube(M, [(0, 3.7, 0.9), (0, 7.4, 0.7)], 0.09, 'woodd', 5)
    tube(M, [(0, 2.6, -0.2), (0, 6.2, -4.3)], 0.07, 'woodd', 5)
    if q:
        tube(M, [(0, 7.2, 0.7), (0, 6.2, -4.3)], 0.02, 'black', 3, caps=False)
        tube(M, [(0, 7.2, 0.7), (0, 2.6, 5.8)], 0.02, 'black', 3, caps=False)
        for z, c in ((-3.4, 'orange'), (-2.4, 'blue'), (-3.0, 'cont4')):
            box(M, (0.5 if c == 'blue' else -0.6, 1.35, z), (1.0, 0.7, 0.8), c, bottom=False)
        for i in range(5):
            a = -3.6 + i * 1.7
            for s in (-1, 1):
                ball(M, (s * 2.12, 0.75, a), (0.13, 0.27, 0.27), 'rubber', 6, 3)
    return M


def ship(q):
    """a cargo ship, 74 m"""
    M = Mesh()
    hull(M, [(-36, 5.2, 7.0, 3.5, 1.0), (-28, 6.2, 6.6, 5.8, 3.0), (0, 6.4, 6.4, 6.2, 3.4), (22, 6.2, 6.8, 5.4, 3.2), (32, 3.6, 8.2, 2.0, 2.4), (39, 0.3, 9.6, 0.1, 0.4)],
         'navy', 'rust', nz=11 if q else 6)
    box(M, (0, 10.6, -28), (10.6, 8.2, 8.5), 'white', bottom=False)
    box(M, (0, 16.0, -28.5), (12.4, 2.8, 6.0), 'white')
    box(M, (0, 16.2, -25.45), (11.4, 1.3, 0.14), 'glass', bottom=False)
    box(M, (0, 13.5, -33.6), (3.4, 9.0, 3.0), 'orange', bottom=False)
    tube(M, [(0, 17.4, -28), (0, 23, -28)], 0.18, 'white', 4)
    tube(M, [(0, 8.0, 34), (0, 15, 33.5)], 0.18, 'white', 4)
    if q:
        for y in (8.6, 11.4):
            for s in (-1, 1):
                for z in (-30.5, -28, -25.8):
                    box(M, (s * 5.33, y, z), (0.08, 0.9, 1.0), 'glass', bottom=False)
            for x in (-3.6, -1.2, 1.2, 3.6):
                box(M, (x, y, -23.72), (1.0, 0.9, 0.08), 'glass', bottom=False)
    cs = ['cont1', 'cont2', 'cont3', 'cont4', 'lgrey', 'rust']
    r = np.random.default_rng(8)
    for j in range(6):
        z = -19 + j * 7.6
        hh = r.integers(2, 5)
        for i in range(4 if q else 2):
            w = 2.55 if q else 5.1
            x = (-3.85 + i * 2.57) if q else (-2.56 + i * 5.13)
            for k in range(max(1, hh - (r.random() < 0.4)) if q else 1):
                h = 2.6 if q else 2.6 * hh
                box(M, (x, 6.3 + h * (k + 0.5), z), (w * 0.97, h * 0.98, 6.6), cs[r.integers(0, 6)], bottom=False)
    return M


def rock(q, seed, mats, sharp=1.0):
    r = np.random.default_rng(seed)
    M = Mesh()
    n, k = (9, 5) if q else (6, 3)
    a = np.arange(n) * 2 * np.pi / n
    wob = r.uniform(0.78, 1.22, (6, 9))
    rings = []
    for j in range(k + 1):
        t = j / k
        rad = (1.0 - t ** 2.2) ** 0.7 * 2.2 + 0.12
        w = wob[int(round(t * 5))][(np.arange(n) * 9 // n)]
        sh = r.uniform(-0.16, 0.16, 2) * t * 2.5
        rings.append(np.stack([np.cos(a) * rad * w + sh[0], np.full(n, -1.0 + t * 3.3 * sharp) + (w - 1) * 1.2 * t, np.sin(a) * rad * 0.85 * w + sh[1]], 1))
    loft(M, rings, lambda j, i: mats[(j * 5 + i * 3) % len(mats)], cap1=True)
    return M


def umbrella(q):
    M = Mesh()
    tube(M, [(0, -0.3, 0), (0.12, 2.3, 0)], 0.035, 'white', 4, caps=False)
    n = 8 if q else 6
    loft(M, [ring(n, 1.35, 1.35, 1.85, 0.12), ring(n, 0.75, 0.75, 2.25, 0.12), ring(n, 0.04, 0.04, 2.42, 0.12)], lambda k, i: 'red' if i % 2 else 'white', cap1=True)
    loft(M, [ring(n, 1.35, 1.35, 1.84, 0.12)[::-1], ring(n, 0.04, 0.04, 2.36, 0.12)[::-1]], 'cream', flip=True)
    box(M, (1.3, 0.05, 0.9), (0.8, 0.08, 1.9), 'teal', yaw=0.3, bottom=False)
    return M


def gull(q):
    M = Mesh()
    P = [(0, 0, -0.34), (0, 0.02, -0.15), (0, 0.03, 0.08), (0, 0.05, 0.25), (0, 0.03, 0.36)]
    tube(M, P, [0.02, 0.07, 0.085, 0.05, 0.012], lambda k, i: 'orange' if k == 3 else 'feather', 5 if q else 4)
    for s in (-1, 1):
        v = [(s * 0.05, 0.05, 0.14), (s * 0.05, 0.05, -0.10), (s * 0.42, 0.13, -0.06), (s * 0.40, 0.14, 0.16), (s * 0.82, 0.08, -0.12)]
        f = [(0, 1, 2, 3), (3, 2, 4)]
        M.add(v, f, ['feather', 'dgrey'], tag=2)
        M.add(v, [x[::-1] for x in f], ['feather', 'dgrey'], tag=2)
    return M


def pontoon(q):
    """a floating platform with flags: where the relay's riders wait"""
    M = Mesh()
    box(M, (0, 0.18, 0), (9.0, 0.55, 5.0), 'blue', top='woodl')
    if q:
        for x in (-4.3, 4.3):
            for z in (-2.3, 2.3):
                tube(M, [(x, 0.4, z), (x, 3.0, z)], 0.05, 'white', 4)
                M.add([(x, 2.95, z), (x, 2.35, z), (x + 0.9, 2.65, z)], [(0, 1, 2), (2, 1, 0)], 'red' if x < 0 else 'yellow')
        for x in range(-4, 5, 2):
            for s in (-1, 1):
                ball(M, (x, 0.12, s * 2.55), (0.28, 0.24, 0.16), 'rubber', 6, 3)
    return M


def tower(q):
    """the race control: a hut on legs with a flag"""
    M = Mesh()
    for x in (-1.3, 1.3):
        for z in (-1.3, 1.3):
            tube(M, [(x * 1.25, -2.5, z * 1.25), (x, 4.2, z)], 0.12, 'white', 5 if q else 3, caps=False)
    box(M, (0, 4.3, 0), (4.0, 0.2, 4.0), 'woodl')
    box(M, (0, 5.4, -0.3), (2.8, 2.0, 2.6), 'red', bottom=False)
    box(M, (0, 5.7, 1.03), (2.2, 0.8, 0.08), 'glass', bottom=False)
    gable(M, (0, 6.4, -0.3), (2.8, 2.6), 0.9, 'white', 'red', over=0.5)
    if q:
        for a, b in (((-1.95, 1.95), (1.95, 1.95)), ((-1.95, -1.95), (-1.95, 1.95)), ((1.95, -1.95), (1.95, 1.95))):
            tube(M, [(a[0], 5.3, a[1]), (b[0], 5.3, b[1])], 0.05, 'white', 4)
        tube(M, [(1.2, 7.0, -0.3), (1.2, 9.4, -0.3)], 0.05, 'white', 4)
        M.add([(1.2, 9.3, -0.3), (1.2, 8.4, -0.3), (2.7, 8.8, -0.1)], [(0, 1, 2), (2, 1, 0)], 'orange')
    return M


ICE = ['ice', 'white', 'ice', 'ice']
PROPS = {
    'boyar': lambda q: buoy(q, 'red'), 'boyaa': lambda q: buoy(q, 'yellow'), 'mark': mark, 'arch': arch, 'ramp': ramp,
    'dock': dock, 'hut': hut, 'casa1': lambda q: house(q, 'cream', 'roof'), 'casa2': lambda q: house(q, 'white', 'roof'),
    'casa3': lambda q: house(q, 'sailc', 'dgrey'), 'cabin': cabin, 'warehouse': warehouse, 'containers': containers, 'crane': crane,
    'faro': lighthouse, 'velero': sailboat, 'pesquero': fishing, 'carguero': ship, 'rock1': lambda q: rock(q, 1, ['rock', 'rockd', 'rock', 'rockl']),
    'rock2': lambda q: rock(q, 2, ['rockd', 'rock', 'rockd']), 'ice1': lambda q: rock(q, 5, ICE, 1.3), 'ice2': lambda q: rock(q, 6, ICE, 0.7),
    'umbrella': umbrella, 'gull': gull, 'pontoon': pontoon, 'tower': tower,
}

if __name__ == '__main__':
    want = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else list(PROPS)
    for n in want:
        for q in (1, 0):
            save(os.path.join(OUT, 'p_%s_%d.npz' % (n, 1 - q)), PROPS[n](q), angle=35 if 'rock' not in n and 'ice' not in n else 20)
