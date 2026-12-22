"""
MAREJADA - the modelling kit: meshes as numpy arrays, made of lofts, boxes
and tubes; Blender only decimates, splits the normals and casts the rays of
the ambient occlusion. x right, y up, z forward, metres (Blender's own axes
are not used: nothing is rendered from here but the trees).
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gen'))
from mats import IDX  # noqa: E402


class Mesh:
    def __init__(self):
        self.v, self.t, self.m, self.g = [], [], [], []
        self.n = 0

    def add(self, v, faces, mat, tag=0):
        """faces: tuples of 3 or 4 indices, counter-clockwise from outside;
        mat: a name or one a face"""
        v = np.asarray(v, float).reshape(-1, 3)
        b = self.n
        self.v.append(v)
        self.g += [tag] * len(v)
        self.n += len(v)
        for i, f in enumerate(faces):
            m = IDX[mat if isinstance(mat, str) else mat[i]]
            f = [b + k for k in f]
            for k in range(1, len(f) - 1):
                self.t.append((f[0], f[k], f[k + 1]))
                self.m.append(m)
        return b

    def join(self, o, mat=None):
        """o: another Mesh, already placed"""
        b = self.n
        v, t, m, g = o.arrays()
        self.v.append(v)
        self.n += len(v)
        self.t += [tuple(b + k for k in f) for f in t]
        self.m += list(m)
        self.g += list(g)

    def arrays(self):
        return (np.concatenate(self.v) if self.v else np.zeros((0, 3)), np.array(self.t, int).reshape(-1, 3),
                np.array(self.m, int), np.array(self.g, int))

    def moved(self, pos=(0, 0, 0), yaw=0.0, scale=1.0, pitch=0.0, roll=0.0):
        v, t, m, g = self.arrays()
        o = Mesh()
        s = np.asarray(scale, float) * np.ones(3)
        v = v * s
        if roll:
            c, q = math.cos(roll), math.sin(roll)
            v = np.stack([v[:, 0] * c + v[:, 1] * q, -v[:, 0] * q + v[:, 1] * c, v[:, 2]], 1)
        if pitch:
            c, q = math.cos(pitch), math.sin(pitch)
            v = np.stack([v[:, 0], v[:, 1] * c + v[:, 2] * q, -v[:, 1] * q + v[:, 2] * c], 1)
        c, q = math.cos(yaw), math.sin(yaw)
        v = np.stack([v[:, 0] * c + v[:, 2] * q, v[:, 1], -v[:, 0] * q + v[:, 2] * c], 1)
        o.v = [v + np.asarray(pos, float)]
        o.t = [tuple(f) for f in t] if s.prod() > 0 else [(f[0], f[2], f[1]) for f in t]
        o.m, o.g, o.n = list(m), list(g), len(v)
        return o


def _outward(v, faces, c):
    """turns the faces so that, on the whole, they look away from c"""
    q = 0.0
    for f in faces:
        p = v[list(f)]
        n = sum(np.cross(p[k] - p[0], p[k + 1] - p[0]) for k in range(1, len(f) - 1))
        q += n @ (p.mean(0) - c)
    return faces if q >= 0 else [f[::-1] for f in faces]


def loft(M, rings, mat, closed=True, cap0=False, cap1=False, tag=0, flip=False):
    """rings: K x N x 3, in any sense: the skin is turned to face outwards.
    mat: a name, or f(k, i) -> name"""
    R = np.asarray(rings, float)
    K, N = R.shape[:2]
    v = R.reshape(-1, 3)
    faces, ms = [], []
    for k in range(K - 1):
        seg = [(k * N + i, k * N + (i + 1) % N, (k + 1) * N + (i + 1) % N, (k + 1) * N + i) for i in range(N if closed else N - 1)]
        faces += seg
        ms += [mat if isinstance(mat, str) else mat(k, i) for i in range(len(seg))]
    # each segment against its own middle: a bent tube has no single one
    out = []
    w = N if closed else N - 1
    q = 0.0
    for k in range(K - 1):
        c = R[k:k + 2].reshape(-1, 3).mean(0)
        if not closed:
            c = c - (0, np.ptp(R[k:k + 2, :, 1]) * 0.6, 0)
        for f in faces[k * w:(k + 1) * w]:
            p = v[list(f)]
            q += (np.cross(p[1] - p[0], p[2] - p[0]) + np.cross(p[2] - p[0], p[3] - p[0])) @ (p.mean(0) - c)
    out = faces if q >= 0 else [f[::-1] for f in faces]
    mid = v.mean(0)
    if cap0:
        out += _outward(v, [tuple(range(N))], R[min(1, K - 1)].mean(0))
        ms.append(mat if isinstance(mat, str) else mat(0, 0))
    if cap1:
        out += _outward(v, [tuple((K - 1) * N + i for i in range(N))], R[max(K - 2, 0)].mean(0))
        ms.append(mat if isinstance(mat, str) else mat(K - 2, 0))
    return M.add(v, out, ms, tag)


def box(M, c, s, mat, yaw=0.0, top=None, tag=0, taper=1.0, bottom=True):
    """c: the centre, s: full sizes; taper: the top's size over the bottom's"""
    x, y, z = np.asarray(s, float) / 2
    q = taper
    v = np.array([[-x, -y, -z], [x, -y, -z], [x, -y, z], [-x, -y, z],
                  [-x * q, y, -z * q], [x * q, y, -z * q], [x * q, y, z * q], [-x * q, y, z * q]])
    cy, sy = math.cos(yaw), math.sin(yaw)
    v = np.stack([v[:, 0] * cy + v[:, 2] * sy, v[:, 1], -v[:, 0] * sy + v[:, 2] * cy], 1) + np.asarray(c, float)
    f = [(0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0), (4, 7, 6, 5)]
    m = [mat] * 4 + [top or mat]
    if bottom:
        f.append((0, 1, 2, 3))
        m.append(mat)
    f = [_outward(v, [q], v.mean(0))[0] for q in f]
    M.add(v, f, m, tag)


def tube(M, pts, rad, mat, n=6, caps=True, up=(0, 1, 0), tag=0):
    """a tube along points; rad: one, one a point, or (rx, ry) a point"""
    P = np.asarray(pts, float)
    K = len(P)
    rad = [rad] * K if np.isscalar(rad) else list(rad)
    rings = []
    a = np.arange(n) * 2 * np.pi / n + np.pi / n
    for k in range(K):
        d = P[min(k + 1, K - 1)] - P[max(k - 1, 0)]
        d = d / (np.linalg.norm(d) + 1e-9)
        u = np.asarray(up, float)
        if abs(d @ u) > 0.95:
            u = np.array([0.0, 0.0, 1.0])
        x = np.cross(u, d)
        x /= np.linalg.norm(x)
        y = np.cross(d, x)
        rx, ry = rad[k] if not np.isscalar(rad[k]) else (rad[k], rad[k])
        rings.append(P[k] + np.outer(np.cos(a) * rx, x) + np.outer(np.sin(a) * ry, y))
    loft(M, rings, mat, cap0=caps, cap1=caps, tag=tag)


def ball(M, c, r, mat, n=8, k=5, tag=0, half=False):
    """an ellipsoid; mat may be f(latitude 0..1 from the bottom, i)"""
    c = np.asarray(c, float)
    r = np.asarray(r, float) * np.ones(3)
    lat = np.linspace(-np.pi / 2 if not half else 0, np.pi / 2, k + 1)
    lat[0] += 0.02
    lat[-1] -= 0.02
    a = np.arange(n) * 2 * np.pi / n
    rings = [np.stack([np.cos(a) * np.cos(t) * r[0], np.full(n, np.sin(t) * r[1]), np.sin(a) * np.cos(t) * r[2]], 1) + c for t in lat]
    f = mat if isinstance(mat, str) else (lambda q, i: mat(q / k, i / n))
    loft(M, rings, f, flip=True, tag=tag)


def interp(keys, z):
    """rows (z, a, b, c...) of key stations, smoothly between them"""
    K = np.asarray(keys, float)
    zs = K[:, 0]
    out = []
    for q in np.atleast_1d(z):
        i = int(np.clip(np.searchsorted(zs, q) - 1, 0, len(zs) - 2))
        t = np.clip((q - zs[i]) / (zs[i + 1] - zs[i]), 0, 1)
        p0, p1, p2, p3 = K[max(i - 1, 0), 1:], K[i, 1:], K[i + 1, 1:], K[min(i + 2, len(K) - 1), 1:]
        # monotone enough: tangents from the neighbours, limited
        m1, m2 = (p2 - p0) / 2, (p3 - p1) / 2
        d = p2 - p1
        m1 = np.where(np.sign(m1) == np.sign(d), np.clip(m1, -2 * abs(d), 2 * abs(d)), 0)
        m2 = np.where(np.sign(m2) == np.sign(d), np.clip(m2, -2 * abs(d), 2 * abs(d)), 0)
        t2, t3 = t * t, t * t * t
        out.append((2 * t3 - 3 * t2 + 1) * p1 + (t3 - 2 * t2 + t) * m1 + (-2 * t3 + 3 * t2) * p2 + (t3 - t2) * m2)
    return np.array(out)


def split_normals(v, t, m, angle=42.0, poses=None, g=None):
    """one vertex a (position, material-free normal group): corners share a
    normal while their faces turn less than `angle`. Returns v, n, t, map"""
    key = {}
    pid = np.empty(len(v), int)
    for i, p in enumerate(np.round(v * 2000).astype(int)):
        pid[i] = key.setdefault((tuple(p), 0 if g is None else int(g[i])), len(key))
    a, b, c = v[t[:, 0]], v[t[:, 1]], v[t[:, 2]]
    fn = np.cross(b - a, c - a)
    ln = np.linalg.norm(fn, axis=1)
    keep = ln > 1e-9
    t, m, fn, ln = t[keep], m[keep], fn[keep], ln[keep]
    un = fn / ln[:, None]
    inc = {}
    for f in range(len(t)):
        for k in range(3):
            inc.setdefault(pid[t[f, k]], []).append(f)
    ca = math.cos(math.radians(angle))
    out, nrm, src, nt = {}, [], [], np.empty_like(t)
    for f in range(len(t)):
        for k in range(3):
            p = pid[t[f, k]]
            fs = [q for q in inc[p] if un[q] @ un[f] > ca]
            n = sum(fn[q] for q in fs)
            n = n / (np.linalg.norm(n) + 1e-12)
            q = (p, tuple(np.round(n * 24).astype(int)))
            if q not in out:
                out[q] = len(nrm)
                nrm.append(n)
                src.append(t[f, k])
            nt[f, k] = out[q]
    return np.array(src), np.array(nrm), nt, m


def occlusion(v, n, tv, tt, rays=48, dist=None, ground=None, seed=1):
    """how much of the sky each vertex sees, 0..1 (Blender's BVH)"""
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree
    size = np.ptp(tv, axis=0).max()
    dist = dist or size * 0.6
    tree = BVHTree.FromPolygons([Vector(p) for p in tv], [tuple(int(q) for q in f) for f in tt])
    rng = np.random.default_rng(seed)
    d = rng.normal(size=(rays, 3))
    d /= np.linalg.norm(d, axis=1)[:, None]
    out = np.empty(len(v))
    for i in range(len(v)):
        w = d @ n[i]
        e = np.where(w[:, None] < 0, -d, d)
        w = np.abs(w)
        o = Vector(v[i] + n[i] * size * 0.004)
        s = tot = 0.0
        for k in range(rays):
            q = e[k]
            sky = 0.55 + 0.45 * q[1]                        # more light from above
            ww = w[k] * sky
            tot += ww
            hit = tree.ray_cast(o, Vector(q), dist)
            if hit[0] is None:
                s += ww
            else:
                s += ww * 0.55 * min(1, hit[3] / dist)
        out[i] = s / (tot + 1e-9)
    return out


def save(path, M, angle=42.0, poses=None, rays=48, ao_with=None, unit=None):
    """writes the .npz build.py packs. poses: more position sets of the same
    vertices; ao_with: a Mesh that shades this one"""
    v, t, m, g = M.arrays()
    src, n, nt, nm = split_normals(v, t, m, angle, g=g)
    tv, tt = v, t
    if ao_with is not None:
        v2, t2, _, _ = ao_with.arrays()
        tv = np.concatenate([v, v2])
        tt = np.concatenate([t, t2 + len(v)])
    ao = occlusion(v[src], n, tv, tt, rays)
    d = dict(v=v[src], n=n, t=nt, m=nm, ao=ao, g=g[src])
    if poses is not None:
        d['poses'] = np.array([p[src] for p in poses])
    np.savez_compressed(path, **d)
    print('%-28s %5d vertices %5d triangles' % (os.path.basename(path), len(src), len(nt)))
