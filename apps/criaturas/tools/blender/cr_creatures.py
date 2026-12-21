"""cr_creatures.py - Criaturas' creatures, modelled and rendered procedurally.

    Blender -b -P cr_creatures.py -- --out DIR [--only fenix,dragon] [--samples N]
                                     [--stages 0,1,2,3] [--dirs s,e] [--frames 1]
                                     [--zoom 1]

Monster Hop's recipe (apps/monsterhop/tools/blender/SPEC.md): every model is
built from scratch for each frame by a script, no .blend; mh_common owns the
camera (orthographic, the game's 3/4 view from the front-right, 63.25 px per
metre at zoom 1), the sun and the passes. Each frame is rendered as
`light` (the shading on neutral grey) + `id` (the region of every pixel) +
`z` + `shadow`, and the watch colours it `palette[id] * light / 196`: so a
rare creature (one species' body in another's element) is the same frames
with the other element's palette, at no cost in art.

Regions (ids):
    1 body   2 second (wings, mane, ears)   3 accent (beak, horns, crest)
    4 glow (flames, foxfire: emissive)      5 belly / cream   6 pupil
    7 catchlight                            8 shell (the young's eggshell)

Every creature is modelled facing -Y (towards the camera), its ground point
at the anchor C.cell(0, 0, 0), and rotated about Z by the facing's yaw.
Four stages: 0 cría (hatchling, in its shell), 1 joven, 2 adulta,
3 ascendida. `t` in [0, 1) is the phase of the idle loop.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', '..', 'monsterhop', 'tools', 'blender'))
import mh_common as C  # noqa: E402
import bpy  # noqa: E402
import bmesh  # noqa: E402
from mathutils import Euler, Matrix, Vector  # noqa: E402


def V(*a):
    return Vector(a if len(a) != 1 else a[0])


# Our own view: a creature is not on Monster Hop's grid, and its face matters
# more than the ground. The camera looks a little down (28 degrees) and from a
# little to the right (12 degrees), 72 px per metre at zoom 1. mh_common reads
# these at call time, so its camera, depth and fitting follow.
CAM_ELEV = math.radians(28.0)
CAM_YAW = math.radians(12.0)
C.S = 72.0
C.F = V((-math.sin(CAM_YAW) * math.cos(CAM_ELEV), math.cos(CAM_YAW) * math.cos(CAM_ELEV),
         -math.sin(CAM_ELEV)))
C.R = V((math.cos(CAM_YAW), math.sin(CAM_YAW), 0.0))
C.UP = C.R.cross(C.F)
if C.UP.z < 0:
    C.UP = -C.UP


# ---- the frame being built --------------------------------------------------

G = dict(scale=1.0, yaw=0.0, objs=[], n=0)
DIRS = {'s': 0.0, 'e': 90.0, 'n': 180.0, 'w': -90.0, 'se': 40.0}


def xf(p):
    """local (metres, facing -Y) -> world, through the stage scale and the yaw"""
    s = G['scale']
    a = math.radians(G['yaw'])
    c, sn = math.cos(a), math.sin(a)
    x, y, z = p[0] * s, p[1] * s, p[2] * s
    A = C.cell(0, 0, 0)
    return V((A.x + c * x - sn * y, A.y + sn * x + c * y, A.z + z))


def _obj(bm, key, smooth=True, subsurf=1):
    G['n'] += 1
    me = bpy.data.meshes.new('cr%d' % G['n'])
    bm.to_mesh(me)
    bm.free()
    if smooth:
        for p in me.polygons:
            p.use_smooth = True
    ob = bpy.data.objects.new(me.name, me)
    C.link(ob)
    C.assign(ob, key)
    if subsurf:
        m = ob.modifiers.new('sub', 'SUBSURF')
        m.levels = subsurf
        m.render_levels = subsurf
    G['objs'].append(ob)
    return ob


def ell(c, r, key, rot=(0, 0, 0), seg=(20, 12), subsurf=1):
    """an ellipsoid: centre, radii, Euler rotation in degrees (local frame)"""
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=seg[0], v_segments=seg[1], radius=1.0)
    R = Euler([math.radians(a) for a in rot]).to_matrix()
    for v in bm.verts:
        p = R @ V(v.co.x * r[0], v.co.y * r[1], v.co.z * r[2]) + V(c)
        v.co = xf(p)
    return _obj(bm, key, subsurf=subsurf)


def _catmull(pts, n):
    P = [V(p) for p in pts]
    if len(P) == 2:
        return [P[0].lerp(P[1], i / (n - 1)) for i in range(n)]
    P = [P[0] * 2 - P[1]] + P + [P[-1] * 2 - P[-2]]
    out = []
    segs = len(P) - 3
    for i in range(n):
        u = i / (n - 1) * segs
        k = min(int(u), segs - 1)
        t = u - k
        p0, p1, p2, p3 = P[k], P[k + 1], P[k + 2], P[k + 3]
        out.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t +
                          (-p0 + 3 * p1 - 3 * p2 + p3) * t * t * t))
    return out


def sweep(pts, radii, key, flat=1.0, up=(0, 0, 1), n=14, seg=12, subsurf=1):
    """a tube along a smooth curve through pts; radii along it (interpolated);
    flat < 1 squashes the section across `up` (a leaf, a feather, a flame)"""
    C_ = _catmull(pts, n)
    R_ = [radii[0] + (radii[-1] - radii[0]) * i / (n - 1) for i in range(n)] if len(radii) == 2 \
        else [_interp(radii, i / (n - 1)) for i in range(n)]
    bm = bmesh.new()
    rings = []
    upv = V(up).normalized()
    for i, p in enumerate(C_):
        T = (C_[min(i + 1, n - 1)] - C_[max(i - 1, 0)]).normalized()
        B = T.cross(upv)
        if B.length < 1e-4:
            B = T.cross(V(1, 0, 0))
        B.normalize()
        N = B.cross(T).normalized()
        ring = []
        for k in range(seg):
            a = 2 * math.pi * k / seg
            q = p + B * (math.cos(a) * R_[i]) + N * (math.sin(a) * R_[i] * flat)
            ring.append(bm.verts.new(xf(q)))
        rings.append(ring)
    for i in range(n - 1):
        for k in range(seg):
            k2 = (k + 1) % seg
            bm.faces.new((rings[i][k], rings[i][k2], rings[i + 1][k2], rings[i + 1][k]))
    for ring, p, rev in ((rings[0], C_[0], True), (rings[-1], C_[-1], False)):
        c = bm.verts.new(xf(p))
        for k in range(seg):
            k2 = (k + 1) % seg
            f = (c, ring[k2], ring[k]) if rev else (c, ring[k], ring[k2])
            bm.faces.new(f)
    return _obj(bm, key, subsurf=subsurf)


def _interp(vals, u):
    x = u * (len(vals) - 1)
    k = min(int(x), len(vals) - 2)
    t = x - k
    return vals[k] + (vals[k + 1] - vals[k]) * t


def membrane(pts, key, thick=0.012, bulge=0.0, normal=None):
    """a thin sheet over a fan of points (pts[0] the hub): a dragon's wing.
    bulge pushes the middle of each panel along `normal` (a sail in the wind)"""
    bm = bmesh.new()
    hub = V(pts[0])
    rim = [V(p) for p in pts[1:]]
    nrm = V(normal).normalized() if normal else V(0, 0, 0)
    # each panel: hub, rim[i], rim[i+1], subdivided as a small grid
    n = 5
    for a_, b_ in zip(rim, rim[1:]):
        grid = []
        for i in range(n + 1):
            row = []
            for j in range(n + 1 - i):
                u, v = i / n, j / n
                p = hub + (a_ - hub) * u + (b_ - hub) * v
                w = 1 - u - v
                p = p + nrm * (bulge * 4 * u * v * (1 + w))
                row.append(bm.verts.new(xf(p)))
            grid.append(row)
        for i in range(n):
            for j in range(n - i):
                bm.faces.new((grid[i][j], grid[i + 1][j], grid[i][j + 1]))
                if j < n - i - 1:
                    bm.faces.new((grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]))
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    ob = _obj(bm, key, subsurf=1)
    m = ob.modifiers.new('thick', 'SOLIDIFY')
    m.thickness = thick * G['scale']
    m.offset = 0.0
    return ob


def cone(base, tip, r, key, flat=1.0, up=(0, 0, 1)):
    mid = V(base).lerp(V(tip), 0.5)
    return sweep([base, mid, tip], [r, r * 0.6, 0.004], key, flat=flat, up=up, n=8, seg=10)


def eyes(head_c, head_r, spread=40, lift=12, size=0.32, glow=False):
    """two big glossy eyes on a head (centre, radius), looking forward (-Y)"""
    for side in (-1, 1):
        az = math.radians(spread) * side
        el = math.radians(lift)
        d = V(math.sin(az) * math.cos(el), -math.cos(az) * math.cos(el), math.sin(el))
        c = V(head_c) + d * (head_r * 0.86)
        rr = head_r * size
        ell(c, (rr, rr * 0.55, rr * 1.15), 'glow' if glow else 'pupil',
            rot=(0, 0, math.degrees(az)), seg=(16, 10), subsurf=0)
        g = c + d * (rr * 0.45) + V(-0.25 * rr * side, 0, 0.42 * rr)
        ell(g, (rr * 0.32,) * 3, 'catch', seg=(8, 6), subsurf=0)


def shell(r, h):
    """the bottom half of an eggshell, with a zigzag rim"""
    bm = bmesh.new()
    seg, rings = 24, 6
    verts = []
    for j in range(rings + 1):
        th = math.pi / 2 * j / rings         # 0 bottom .. pi/2 rim
        ring = []
        for k in range(seg):
            a = 2 * math.pi * k / seg
            zig = (0.06 if k % 2 else -0.04) * r if j == rings else 0.0
            rr = r * math.sin(th) if j else 0.0
            z = h * (1 - math.cos(th)) + zig
            ring.append(bm.verts.new(xf(V(rr * math.cos(a), rr * math.sin(a), z))))
        verts.append(ring)
    for j in range(rings):
        for k in range(seg):
            k2 = (k + 1) % seg
            bm.faces.new((verts[j][k], verts[j][k2], verts[j + 1][k2], verts[j + 1][k]))
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    ob = _obj(bm, 'shell', subsurf=1)
    m = ob.modifiers.new('thick', 'SOLIDIFY')
    m.thickness = 0.02 * G['scale']
    return ob


def sinp(t, k=1.0, ph=0.0):
    return math.sin(2 * math.pi * (t * k + ph))


# ---- materials --------------------------------------------------------------

def materials():
    C.mat('body', rough=0.55, id=1)
    C.mat('second', rough=0.6, id=2)
    C.mat('accent', rough=0.45, id=3, spec=0.6)
    C.mat('glow', emit=(1.0, 1.0, 1.0), emit_strength=1.6, id=4)
    C.mat('belly', rough=0.6, id=5)
    C.mat('pupil', rough=0.12, id=6, spec=0.9)
    C.mat('catch', emit=(1.0, 1.0, 1.0), emit_strength=3.0, id=7)
    C.mat('shell', rough=0.5, id=8)


# ---- the phoenix ------------------------------------------------------------

def fenix(st, t):
    br = sinp(t)                       # breathing
    if st == 0:
        shell(0.30, 0.20)
        ell((0, 0, 0.30), (0.27, 0.26, 0.26 + 0.005 * br), 'body')
        ell((0, -0.06, 0.25), (0.17, 0.12, 0.15), 'belly')
        hc = (0, -0.05, 0.56 + 0.006 * br)
        ell(hc, (0.21, 0.2, 0.2), 'body')
        eyes(hc, 0.2, spread=34, lift=8, size=0.34)
        cone((0, -0.22, 0.53), (0, -0.33, 0.50), 0.05, 'accent', flat=0.7)
        for i, a in enumerate((-25, 0, 25)):
            r = math.radians(a)
            tip = (math.sin(r) * 0.1, 0.06, 0.86 + 0.01 * sinp(t, 1, i / 3))
            sweep([(0, 0.0, 0.72), (math.sin(r) * 0.05, 0.03, 0.80), tip], [0.035, 0.012],
                  'glow', n=8)
        for s in (-1, 1):
            ell((s * 0.25, 0.02, 0.33 + 0.02 * br), (0.06, 0.12, 0.08), 'second',
                rot=(20, 0, s * 15))
        return
    k = (0.75, 1.0, 1.12)[st - 1]
    flap = sinp(t) * (8 if st >= 2 else 4)
    body_z = 0.42 * k
    ell((0, 0.04, body_z), (0.24 * k, 0.30 * k, 0.26 * k), 'body', rot=(-15, 0, 0))
    ell((0, -0.08 * k, body_z - 0.04 * k), (0.16 * k, 0.14 * k, 0.17 * k), 'belly', rot=(-15, 0, 0))
    hc = (0, -0.16 * k, body_z + 0.30 * k + 0.008 * br)
    hr = 0.19 * k
    sweep([(0, -0.04 * k, body_z + 0.1 * k), (0, -0.12 * k, body_z + 0.22 * k), hc], [0.12 * k, 0.1 * k],
          'body')
    ell(hc, (hr, hr, hr * 1.02), 'body')
    eyes(hc, hr, spread=36, lift=8, size=0.3)
    cone((0, hc[1] - hr * 0.85, hc[2] - 0.02 * k), (0, hc[1] - hr * 1.65, hc[2] - 0.07 * k),
         0.05 * k, 'accent', flat=0.65)
    ncrest = (2, 3, 5)[st - 1]
    for i in range(ncrest):
        a = (i - (ncrest - 1) / 2) * 0.35
        w = sinp(t, 1, i / ncrest) * 0.015
        base = (math.sin(a) * hr * 0.5, hc[1] + 0.02 * k, hc[2] + hr * 0.8)
        tip = (math.sin(a) * hr * 1.2, hc[1] + 0.20 * k + w, hc[2] + hr * (1.9 + 0.2 * (st == 3)))
        mid = ((base[0] + tip[0]) / 2, (base[1] + tip[1]) / 2 - 0.03 * k, (base[2] + tip[2]) / 2 + 0.03 * k)
        sweep([base, mid, tip], [0.035 * k, 0.006], 'glow' if st == 3 else 'accent', n=9)
    # wings: a fan of feathers each side
    span = (0.42, 0.55, 0.95)[st - 1]
    lift = (5, 18, 40)[st - 1] + flap
    nf = (4, 5, 7)[st - 1]
    for s in (-1, 1):
        root = V(s * 0.20 * k, 0.04 * k, body_z + 0.10 * k)
        ang0 = math.radians(lift - 20)
        ell(root + V(s * 0.10 * k * math.cos(ang0), 0.02 * k, 0.10 * k * math.sin(ang0)),
            (0.13 * k, 0.07 * k, 0.09 * k), 'second', rot=(0, -s * (lift - 20), 0))
        for f in range(nf):
            u = f / (nf - 1)
            ang = math.radians(lift - 70 * u)
            ln = span * k * (0.95 - 0.35 * u)
            tip = root + V(s * math.cos(ang) * ln * 0.8, 0.10 * k + 0.12 * u * k, math.sin(ang) * ln)
            mid = root.lerp(tip, 0.5) + V(0, -0.03 * k, 0.04 * k)
            key = 'glow' if (st == 3 and u < 0.4) else ('accent' if u < 0.25 else 'second')
            sweep([root, mid, tip], [0.07 * k, 0.085 * k, 0.03 * k], key, flat=0.3,
                  up=(0, 1, 0), n=9)
    # tail: flame plumes falling behind
    nt = (3, 5, 7)[st - 1]
    ln = (0.45, 0.75, 1.05)[st - 1] * k
    for i in range(nt):
        a = (i - (nt - 1) / 2) * 0.32
        sw = sinp(t, 1, i / nt) * 0.04 * k
        p0 = V(0, 0.28 * k, body_z - 0.02 * k)
        p1 = p0 + V(math.sin(a) * ln * 0.3 + sw, ln * 0.45, -0.05 * k)
        p2 = p0 + V(math.sin(a) * ln * 0.7 + sw * 2, ln * 0.85, -0.18 * k + 0.12 * k * abs(math.sin(a)))
        sweep([p0, p1, p2], [0.05 * k, 0.045 * k, 0.01], 'accent' if i % 2 else 'second', flat=0.45,
              up=(0, 0, 1), n=10)
        sweep([p1.lerp(p2, 0.55), p2], [0.03 * k, 0.008], 'glow', flat=0.5, n=6)
    # legs
    for s in (-1, 1):
        hip = V(s * 0.09 * k, 0.0, body_z - 0.18 * k)
        foot = V(s * 0.10 * k, -0.03 * k, 0.03)
        sweep([hip, foot], [0.03 * k, 0.022 * k], 'accent', n=5, seg=8)
        for d in (-25, 0, 25):
            r = math.radians(d)
            cone(foot, foot + V(math.sin(r) * 0.07 * k, -math.cos(r) * 0.08 * k, -0.02), 0.016 * k,
                 'accent')
    if st == 3:                          # embers floating round it
        for i in range(6):
            a = 2 * math.pi * (i / 6 + t / 6)
            ell((math.cos(a) * 0.55, math.sin(a) * 0.45, 0.5 + 0.25 * math.sin(a * 2 + 1)),
                (0.025, 0.025, 0.035), 'glow', subsurf=0, seg=(8, 6))


# ---- the dragon --------------------------------------------------------------

def dragon(st, t):
    br = sinp(t)
    if st == 0:
        shell(0.31, 0.21)
        ell((0, 0.02, 0.30), (0.27, 0.27, 0.25 + 0.005 * br), 'body')
        ell((0, -0.10, 0.27), (0.17, 0.12, 0.16), 'belly')
        hc = (0, -0.06, 0.58 + 0.006 * br)
        ell(hc, (0.22, 0.2, 0.19), 'body')
        ell((0, -0.22, 0.54), (0.12, 0.1, 0.08), 'body')
        eyes(hc, 0.2, spread=36, lift=10, size=0.34)
        for s in (-1, 1):
            cone((s * 0.10, 0.0, 0.74), (s * 0.13, 0.06, 0.84), 0.035, 'accent')
            sweep([(s * 0.18, 0.08, 0.42), (s * 0.30, 0.14, 0.52 + 0.02 * br)], [0.05, 0.02],
                  'second', flat=0.3, up=(0, 1, 0), n=6)
        return
    k = (0.78, 1.0, 1.15)[st - 1]
    flap = sinp(t)
    bz = 0.40 * k
    # tail
    sw = sinp(t, 1, 0.25) * 0.06 * k
    tl = (0.45, 0.65, 0.85)[st - 1] * k
    tp = [(0, 0.22 * k, bz - 0.05 * k), (sw, 0.22 * k + tl * 0.5, 0.12 * k),
          (sw * 2.2, 0.22 * k + tl, 0.10 * k)]
    sweep(tp, [0.13 * k, 0.07 * k, 0.02 * k], 'body', n=14)
    tip = V(tp[-1])
    cone(tip + V(0, -0.02, 0), tip + V(0, 0.14 * k, 0.04 * k), 0.07 * k, 'accent', flat=0.35,
         up=(0, 0, 1))
    # body and belly
    ell((0, 0.06 * k, bz), (0.24 * k, 0.32 * k, 0.24 * k), 'body')
    ell((0, -0.10 * k, bz - 0.02 * k), (0.17 * k, 0.16 * k, 0.19 * k), 'belly')
    # legs
    for s in (-1, 1):
        for fy, r in ((-0.13, 0.065), (0.20, 0.075)):
            hip = V(s * 0.17 * k, fy * k, bz - 0.06 * k)
            foot = V(s * 0.19 * k, (fy - 0.03) * k, 0.05 * k)
            sweep([hip, foot], [r * k, r * k * 0.8], 'body', n=5)
            ell(foot + V(0, -0.03 * k, -0.02 * k), (0.07 * k, 0.09 * k, 0.045 * k), 'body')
    # back spikes
    ns = (3, 5, 7)[st - 1]
    for i in range(ns):
        u = i / max(ns - 1, 1)
        p = V(0, (-0.10 + 0.36 * u) * k, bz + (0.22 - 0.05 * u) * k)
        cone(p, p + V(0, 0.05 * k, 0.10 * k * (1 - 0.3 * u)), 0.04 * k,
             'glow' if st == 3 else 'accent', flat=0.4, up=(1, 0, 0))
    # neck and head
    hc = V(0, -0.20 * k, bz + 0.36 * k + 0.01 * br)
    hr = 0.18 * k
    sweep([(0, -0.08 * k, bz + 0.1 * k), (0, -0.16 * k, bz + 0.24 * k), hc], [0.13 * k, 0.11 * k],
          'body')
    ell(hc, (hr, hr * 1.05, hr * 0.95), 'body')
    ell(hc + V(0, -hr * 1.0, -hr * 0.25), (hr * 0.62, hr * 0.75, hr * 0.5), 'body')
    for s in (-1, 1):
        ell(hc + V(s * hr * 0.25, -hr * 1.65, -hr * 0.12), (0.018 * k,) * 3, 'pupil', subsurf=0,
            seg=(8, 6))
    eyes(hc, hr, spread=40, lift=14, size=0.3, glow=(st == 3))
    hl = (0.12, 0.2, 0.3)[st - 1] * k
    for s in (-1, 1):
        b = hc + V(s * hr * 0.45, hr * 0.3, hr * 0.7)
        sweep([b, b + V(s * hl * 0.2, hl * 0.6, hl * 0.5), b + V(s * hl * 0.15, hl * 1.2, hl * 0.6)],
              [0.035 * k, 0.006], 'glow' if st == 3 else 'accent', n=8)
    # wings: a membrane between finger bones
    span = (0.38, 0.6, 0.82)[st - 1] * k
    up = (0.25, 0.45, 0.7)[st - 1] + 0.12 * flap
    for s in (-1, 1):
        root = V(s * 0.16 * k, 0.02 * k, bz + 0.16 * k)
        elbow = root + V(s * span * 0.45, 0.05 * k, span * (0.25 + up * 0.6))
        fingers = [elbow + V(s * span * (0.55 - 0.15 * j), 0.08 * k + 0.1 * j * k,
                             span * (0.15 - 0.35 * j)) for j in range(3)]
        sweep([root, elbow], [0.035 * k, 0.025 * k], 'body', n=5, seg=8)
        for f in fingers:
            sweep([elbow, f], [0.02 * k, 0.008], 'body', n=5, seg=8)
        # the membrane, from the elbow over the fingers back to the body
        tail_pt = root + V(s * 0.04 * k, 0.22 * k, -0.04 * k)
        pts = [elbow, root + V(0, 0, 0.02 * k)] + [elbow.lerp(fingers[0], 0.15)] + fingers + [tail_pt]
        rim = [pts[1]] + fingers[::-1] + [tail_pt]
        rim = [pts[1], elbow.lerp(fingers[0], 0.25)] + fingers + [tail_pt]
        membrane([elbow] + rim[1:] , 'second', bulge=0.03 * k, normal=(0, 1, 0))
        membrane([root, elbow, tail_pt], 'second', bulge=0.02 * k, normal=(0, 1, 0))
    if st == 3:
        ell((0, -0.24 * k, bz + 0.05 * k), (0.05 * k, 0.03 * k, 0.06 * k), 'glow', subsurf=0)


# ---- the kitsune --------------------------------------------------------------

def kitsune(st, t):
    br = sinp(t)
    nt = (1, 3, 5, 9)[st]
    if st == 0:
        k = 0.74
    else:
        k = (0.8, 1.0, 1.1)[st - 1]
    bz = 0.30 * k
    # sitting body
    ell((0, 0.06 * k, bz), (0.20 * k, 0.24 * k, 0.28 * k + 0.004 * br), 'body', rot=(-12, 0, 0))
    ell((0, -0.08 * k, bz + 0.02 * k), (0.13 * k, 0.10 * k, 0.20 * k), 'belly', rot=(-12, 0, 0))
    for s in (-1, 1):                      # front legs and paws
        sweep([(s * 0.09 * k, -0.08 * k, bz), (s * 0.09 * k, -0.12 * k, 0.04 * k)], [0.05 * k, 0.04 * k],
              'body', n=5)
        ell((s * 0.09 * k, -0.15 * k, 0.03 * k), (0.05 * k, 0.07 * k, 0.035 * k), 'belly')
        ell((s * 0.15 * k, 0.14 * k, 0.09 * k), (0.08 * k, 0.15 * k, 0.09 * k), 'body')
    # head
    hc = V(0, -0.06 * k, bz + 0.36 * k + 0.006 * br)
    hr = (0.2 if st == 0 else 0.17) * k
    ell(hc, (hr * 1.05, hr, hr), 'body')
    ell(hc + V(0, -hr * 0.95, -hr * 0.28), (hr * 0.45, hr * 0.7, hr * 0.38), 'belly')
    ell(hc + V(0, -hr * 1.6, -hr * 0.22), (0.02 * k, 0.02 * k, 0.018 * k), 'pupil', subsurf=0,
        seg=(8, 6))
    for s in (-1, 1):
        ell(hc + V(s * hr * 0.7, -hr * 0.45, -hr * 0.35), (hr * 0.4, hr * 0.3, hr * 0.3), 'belly')
    eyes(hc, hr, spread=38, lift=10, size=0.3)
    el = (1.0 if st == 0 else 1.15) * hr
    for s in (-1, 1):                      # ears
        b = hc + V(s * hr * 0.55, hr * 0.05, hr * 0.65)
        tip = b + V(s * el * 0.35, el * 0.1, el * 1.1)
        sweep([b, b.lerp(tip, 0.5) + V(s * 0.01, 0, 0), tip], [hr * 0.42, hr * 0.28, 0.006], 'body',
              flat=0.45, up=(0, 1, 0), n=8)
        sweep([b + V(0, -0.012 * k, 0.02 * k), tip + V(0, -0.012 * k, -el * 0.25)],
              [hr * 0.25, 0.004], 'second', flat=0.3, up=(0, 1, 0), n=6)
        if st == 3:
            ell(hc + V(s * hr * 0.45, -hr * 0.7, hr * 0.35), (0.02 * k, 0.01 * k, 0.035 * k), 'glow',
                subsurf=0, seg=(8, 6))
    # tails, fanned behind
    tl = (0.35, 0.5, 0.62, 0.7)[st] * (k / max(k, 1e-3))
    for i in range(nt):
        u = 0.5 if nt == 1 else i / (nt - 1)
        spread = (0, 1.4, 2.0, 2.6)[st]
        a = (u - 0.5) * spread
        sw = sinp(t, 1, u * 0.5) * 0.12
        root = V(0, 0.22 * k, 0.12 * k)
        d = V(math.sin(a + sw * 0.3), math.cos(a + sw * 0.3) * 0.6, 0.9).normalized()
        p1 = root + d * tl * 0.5 + V(0, 0.08 * k, 0)
        p2 = root + d * tl * 1.0 + V(math.sin(a) * 0.08, 0.02 * k, 0.12 * k)
        sweep([root, p1, p2], [0.05 * k, 0.11 * k, 0.03 * k], 'body', n=12)
        tipk = 'glow' if st >= 2 else 'second'
        sweep([p1.lerp(p2, 0.6), p2 + d * 0.06 * k], [0.08 * k, 0.02 * k], tipk, n=6)
    if st >= 2:                            # foxfire
        nw = 2 if st == 2 else 5
        for i in range(nw):
            a = 2 * math.pi * (i / nw + t / nw)
            ell((math.cos(a) * 0.45 * k, math.sin(a) * 0.35 * k + 0.1, (0.55 + 0.12 * math.sin(a * 3)) * k),
                (0.035 * k, 0.035 * k, 0.05 * k), 'glow', subsurf=0, seg=(10, 8))


SPECIES = {'fenix': fenix, 'dragon': dragon, 'kitsune': kitsune}
STAGE_NAMES = ['cria', 'joven', 'adulta', 'ascendida']


def main():
    import argparse
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--only', default='fenix,dragon,kitsune')
    ap.add_argument('--stages', default='0,1,2,3')
    ap.add_argument('--dirs', default='s')
    ap.add_argument('--frames', type=int, default=1)
    ap.add_argument('--samples', type=int, default=48)
    ap.add_argument('--zoom', type=float, default=1.0)
    ap.add_argument('--cpu', action='store_true')
    a = ap.parse_args(argv)
    out = os.path.abspath(a.out)
    for sp in a.only.split(','):
        for st in [int(x) for x in a.stages.split(',')]:
            for d in a.dirs.split(','):
                for f in range(a.frames):
                    C.reset('neutral', cpu=a.cpu)
                    materials()
                    G.update(objs=[], yaw=DIRS[d], scale=1.0)
                    SPECIES[sp](st, f / a.frames)
                    name = '%s_%d_%s_%02d%s' % (sp, st, d, f, '_x%g' % a.zoom if a.zoom != 1 else '')
                    C.render_sprite(out, name, G['objs'], C.cell(0, 0, 0),
                                    passes=('light', 'id', 'z', 'shadow'), shadow_z=0.0,
                                    bounce_ground=0.0, samples=a.samples, kind='char',
                                    zoom=a.zoom,
                                    extra=dict(species=sp, stage=st, dir=d, frame=f,
                                               frames=a.frames))
                    print('rendered', name, flush=True)
                    C.save_meta(out)


if __name__ == '__main__':
    main()
