"""
MAREJADA - the places: 1024 x 1024 m each, from code.

For each one: the heights every 4 m, a texture of its own for every 64 m
square of land (0.5 m a texel, 8 bits, one palette a place), the plants, the
things, what one crashes against, and the course.

x grows to the east, z to the north; the middle is (0, 0).

Entries (P is the place's number):
  wP_h      257 x 257 x i16, 1/16 m over the sea
  wP_ci     256 x u16: where each square's texture starts, in 256 bytes, with
            its size in the two high bits (0: 128 texels, 1: 64, 2: 32: the far
            from the course need less); 0xFFFF for none
  wP_tex    each one with its smaller sizes behind, down to 16 x 16
  wP_pal    256 x 3 bytes
  wP_tree   n x (i16 x, z, y in 1/16 m; u8 kind, u8 size in 1/64)
  wP_obj    n x (i16 x, z, y in 1/16 m; i16 yaw in 1/8192 rad; u8 kind,
                 u8 flags, u8 size in 1/64, u8 0; i16 path radius 1/16 m, i16 speed cm/s)
  wP_col    n x (i16 x0, z0, x1, z1, r in 1/16 m; i16 top in 1/16 m)
  wP_path   n x (i16 x, z in 1/16 m), a point every 4 m, closed
  wP_buoy   n x (i16 x, z in 1/16 m; u16 path index; i8 side: -1 it goes on the left; u8 0)
Sprites: spr_pal, spr_<name> (three sizes, one after another).
"""
import json
import math
import os
import struct

import numpy as np
from PIL import Image

from noise import fbm, perlin, ridged, smooth

HERE = os.path.dirname(os.path.abspath(__file__))
SPR = os.path.join(HERE, '..', '..', 'assets', 'sprites')
N, CELL, ORG = 256, 4.0, -512.0

# the kinds of things: the order is mj_world.h's
OBJ = ['boyar', 'boyaa', 'mark', 'arch', 'ramp', 'dock', 'hut', 'casa1', 'casa2', 'casa3', 'cabin', 'warehouse', 'containers', 'crane',
       'faro', 'velero', 'pesquero', 'carguero', 'rock1', 'rock2', 'ice1', 'ice2', 'umbrella', 'gull', 'pontoon', 'tower', 'lancha']
SPRITES = ['palm1', 'palm2', 'palm3', 'broad', 'bush', 'flor', 'pine1', 'pine2', 'snowpine']
F_FLOAT, F_PATH = 1, 2          # rides the waves; goes round in circles

hexc = lambda h: np.array([(h >> 16) & 255, (h >> 8) & 255, h & 255], float) / 255


# ---- the course ----

def spline(P, step=4.0):
    """closed, centripetal enough: Catmull-Rom, then a point every step metres"""
    P = np.asarray(P, float)
    n = len(P)
    out = []
    for i in range(n):
        a, b, c, d = P[i - 1], P[i], P[(i + 1) % n], P[(i + 2) % n]
        for t in np.linspace(0, 1, 40, endpoint=False):
            out.append(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3))
    out = np.array(out)
    seg = np.linalg.norm(np.roll(out, -1, 0) - out, axis=1)
    s = np.concatenate([[0], np.cumsum(seg)])
    L = s[-1]
    k = int(round(L / step))
    q = np.arange(k) * L / k
    cl = np.vstack([out, out[:1]])
    return np.stack([np.interp(q, s, cl[:, 0]), np.interp(q, s, cl[:, 1])], 1), L


def curvature(p, w=4):
    """signed, 1/m: > 0 turns right (x east, z north, clockwise)"""
    d = np.roll(p, -w, 0) - np.roll(p, w, 0)
    h = np.unwrap(np.arctan2(d[:, 0], d[:, 1]))
    k = np.empty(len(p))
    for i in range(len(p)):
        a, b = h[(i - w) % len(p)], h[(i + w) % len(p)]
        k[i] = (b - a + np.pi) % (2 * np.pi) - np.pi
    return k / (2 * w * 4.0)


def buoys(p, off=6.5, sep=16):
    """one inside each corner; on long straights, one to each side in turn"""
    k = curvature(p)
    n = len(p)
    pick = []
    for i in np.argsort(-abs(k)):
        if abs(k[i]) < 1 / 95:
            break
        if i < 14 or i > n - 10:
            continue
        if all(min(abs(i - j), n - abs(i - j)) >= sep for j, _ in pick):
            pick.append((int(i), 1 if k[i] > 0 else -1))
    pick.sort()
    ext, last, side = [], 0, 1
    for i, s in pick + [(n, 1)]:
        gap = i - last
        m = int(gap // 34)
        for q in range(1, m + 1):
            j = last + gap * q // (m + 1)
            if j >= 14 and j < n - 10:
                side = -side
                ext.append((j, side))
        last = i
        side = s
    out = []
    for i, s in sorted(pick + ext):
        d = p[(i + 1) % n] - p[i - 1]
        d /= np.linalg.norm(d)
        r = np.array([d[1], -d[0]])                 # to the right of the way
        out.append((*(p[i] + r * s * off), i, s))
    return out


def seg_dist(X, Z, a, b):
    ax, az = a
    dx, dz = b[0] - ax, b[1] - az
    t = np.clip(((X - ax) * dx + (Z - az) * dz) / (dx * dx + dz * dz + 1e-9), 0, 1)
    return np.hypot(X - ax - dx * t, Z - az - dz * t)


def rect_in(X, Z, cx, cz, w, d, yaw=0.0):
    """metres inside a rectangle (negative outside)"""
    c, s = math.cos(yaw), math.sin(yaw)
    x, z = (X - cx) * c - (Z - cz) * s, (X - cx) * s + (Z - cz) * c
    qx, qz = np.abs(x) - w / 2, np.abs(z) - d / 2
    return -(np.hypot(np.maximum(qx, 0), np.maximum(qz, 0)) + np.minimum(np.maximum(qx, qz), 0))


class Place:
    fine = 40           # metres to the course that get the whole texture

    def __init__(self, num, name, pts, seed):
        self.num, self.name, self.seed = num, name, seed
        self.path, self.length = spline(pts)
        self.trees, self.objs, self.cols, self.paint = [], [], [], []
        self.rng = np.random.default_rng(seed)
        g = ORG + np.arange(N + 1) * CELL
        self.X, self.Z = np.meshgrid(g, g)
        # metres to the course
        d = np.full(self.X.shape, 1e9)
        p = self.path
        for i in range(0, len(p), 2):
            d = np.minimum(d, seg_dist(self.X, self.Z, p[i], p[(i + 2) % len(p)]))
        self.dc = d

    def h(self, x, z):
        fx, fz = (np.asarray(x) - ORG) / CELL, (np.asarray(z) - ORG) / CELL
        ix, iz = np.clip(np.floor(fx).astype(int), 0, N - 1), np.clip(np.floor(fz).astype(int), 0, N - 1)
        tx, tz = np.clip(fx - ix, 0, 1), np.clip(fz - iz, 0, 1)
        H = self.H
        return (H[iz, ix] * (1 - tx) + H[iz, ix + 1] * tx) * (1 - tz) + (H[iz + 1, ix] * (1 - tx) + H[iz + 1, ix + 1] * tx) * tz

    def slope(self, x, z):
        e = 3.0
        return np.hypot(self.h(x + e, z) - self.h(x - e, z), self.h(x, z + e) - self.h(x, z - e)) / (2 * e)

    def dcourse(self, x, z):
        return np.min(np.hypot(self.path[:, 0] - x, self.path[:, 1] - z))

    def at(self, i, off):
        """a point beside the course: off metres to the right of point i; and its heading"""
        p, n = self.path, len(self.path)
        d = p[(i + 2) % n] - p[(i - 2) % n]
        yaw = math.atan2(d[0], d[1])
        return p[i % n][0] + math.cos(yaw) * off, p[i % n][1] - math.sin(yaw) * off, yaw

    def obj(self, kind, x, z, yaw=0.0, y=None, size=1.0, flags=0, rad=0, speed=0):
        if y is None:
            y = 0.0 if flags & F_FLOAT else float(self.h(x, z))
        self.objs.append((x, z, y, yaw, OBJ.index(kind), flags, size, rad, speed))

    def col(self, x0, z0, x1, z1, r, top=30.0):
        self.cols.append((x0, z0, x1, z1, r, top))

    def dock_line(self, x, z, yaw, n):
        """n sections of dock from (x, z) on, away along yaw"""
        dx, dz = math.sin(yaw), math.cos(yaw)
        for i in range(n):
            self.obj('dock', x + dx * (4 + 8 * i), z + dz * (4 + 8 * i), yaw, y=0.0)
        self.col(x, z, x + dx * 8 * n, z + dz * 8 * n, 1.7, 1.2)

    def scatter(self, kinds, n, cond, space=5.0, size=(0.8, 1.2), dens=None):
        """cond(h, slope, dist to course) -> bool"""
        got, tries = 0, 0
        r = self.rng
        grid = getattr(self, 'grid', {})
        self.grid = grid
        while got < n and tries < n * 60:
            tries += 1
            x, z = r.uniform(-505, 505, 2)
            h = float(self.h(x, z))
            if h < 0.5 or not cond(h, float(self.slope(x, z)), 0):
                continue
            if dens is not None and r.random() > dens(x, z):
                continue
            gx, gz = int(x // 8), int(z // 8)
            if any(math.hypot(x - a, z - b) < space for i in (-1, 0, 1) for j in (-1, 0, 1) for a, b in grid.get((gx + i, gz + j), [])):
                continue
            if any(abs(x - o[0]) < 9 and abs(z - o[1]) < 9 for o in self.objs if OBJ[o[4]] in ('hut', 'casa1', 'casa2', 'casa3', 'cabin', 'warehouse', 'containers', 'crane', 'faro', 'umbrella')):
                continue
            grid.setdefault((gx, gz), []).append((x, z))
            k = kinds[r.integers(0, len(kinds))]
            self.trees.append((x, z, h - 0.15, SPRITES.index(k), r.uniform(*size)))
            got += 1

    # ---- the texture ----

    def chunks(self):
        ids = np.full(256, 0xFFFF, np.uint16)
        rgb = []
        for cz in range(16):
            for cx in range(16):
                blk = self.H[cz * 16:cz * 16 + 17, cx * 16:cx * 16 + 17]
                if blk.max() < -0.7:
                    continue
                ids[cz * 16 + cx] = len(rgb)
                g = (np.arange(128) + 0.5) * 0.5
                X, Z = np.meshgrid(ORG + cx * 64 + g, ORG + cz * 64 + g)
                rgb.append(np.clip(self.shadows(X, Z, self.colour(X, Z)), 0, 1))
        return ids, np.array(rgb)

    def shadows(self, X, Z, c):
        k = np.ones(X.shape)
        x0, z0 = X[0, 0], Z[0, 0]
        for x, z, h, kind, size in self.trees:
            if x < x0 - 6 or x > x0 + 70 or z < z0 - 6 or z > z0 + 70:
                continue
            r = (1.9 if kind <= 2 else 2.6) * size
            d = np.hypot(X - x, Z - z) / r
            k *= 1 - 0.42 * smooth(1.25, 0.3, d)
        for x, z, w, d, yaw in self.paint:
            q = rect_in(X, Z, x, z, w, d, yaw)
            k *= 1 - 0.40 * smooth(-1.6, 0.4, q)
        return c * k[..., None]

    def write(self, pak):
        pre = 'w%d_' % self.num
        ids, rgb = self.chunks()
        n = len(rgb)
        pic = Image.fromarray((rgb[:, ::2, ::2].reshape(n * 64, 64, 3) * 255).astype(np.uint8))
        q = pic.quantize(colors=255, method=Image.MEDIANCUT, dither=Image.NONE)
        pal = np.zeros((256, 3), np.uint8)
        got = np.array(q.getpalette()[:255 * 3], np.uint8).reshape(-1, 3)
        pal[1:1 + len(got)] = got
        pq = Image.new('P', (1, 1))
        pq.putpalette(list(got.reshape(-1)) + [0] * (768 - got.size))
        # how close to the course the land of each square comes
        where = np.full(256, 0xFFFF, np.uint16)
        out = bytearray()
        used = [0, 0, 0]
        for c in range(256):
            if ids[c] == 0xFFFF:
                continue
            j, i = slice(c // 16 * 16, c // 16 * 16 + 17), slice(c % 16 * 16, c % 16 * 16 + 17)
            near = np.where(self.H[j, i] > -0.5, self.dc[j, i], 1e9).min()
            big = 0 if near < self.fine else (1 if near < 150 else 2)
            used[big] += 1
            where[c] = len(out) // 256 | big << 14
            im = rgb[ids[c]]
            for lv in range(4):
                if lv >= big:
                    a = Image.fromarray((np.clip(im, 0, 1) * 255).astype(np.uint8)).quantize(palette=pq, dither=Image.FLOYDSTEINBERG if lv == big else Image.NONE)
                    out += (np.minimum(np.asarray(a), 254) + 1).astype(np.uint8).tobytes()
                im = (im[0::2, 0::2] + im[1::2, 0::2] + im[0::2, 1::2] + im[1::2, 1::2]) / 4
        assert len(out) // 256 < 0x3FFF
        i16 = lambda v: int(np.clip(round(v), -32767, 32767))
        pak.add(pre + 'h', np.clip(np.round(self.H * 16), -32000, 32000).astype('<i2'), w=257, h=257)
        pak.add(pre + 'ci', where.astype('<u2'), w=n)
        pak.add(pre + 'tex', bytes(out), w=n)
        pak.add(pre + 'pal', pal)
        pak.add(pre + 'tree', b''.join(struct.pack('<hhhBB', i16(x * 16), i16(z * 16), i16(h * 16), k, int(s * 64)) for x, z, h, k, s in self.trees), w=len(self.trees))
        pak.add(pre + 'obj', b''.join(struct.pack('<hhhhBBBBhh', i16(x * 16), i16(z * 16), i16(y * 16), i16(((yaw + math.pi) % (2 * math.pi) - math.pi) * 8192),
                                                  k, fl, int(min(255, s * 64)), 0, i16(r * 16), i16(v * 100)) for x, z, y, yaw, k, fl, s, r, v in self.objs), w=len(self.objs))
        pak.add(pre + 'col', b''.join(struct.pack('<hhhhhh', *(i16(q * 16) for q in c)) for c in self.cols), w=len(self.cols))
        pak.add(pre + 'path', np.round(self.path * 16).astype('<i2'), w=len(self.path))
        b = buoys(self.path)
        pak.add(pre + 'buoy', b''.join(struct.pack('<hhHbB', i16(x * 16), i16(z * 16), i, s, 0) for x, z, i, s in b), w=len(b))
        print('  %-8s %d m, %d buoys, squares of land %s (%d KB), %d plants, %d things' % (self.name, self.length, len(b), used, len(out) // 1024, len(self.trees), len(self.objs)))
        dbg = os.environ.get('MJ_DEBUG')
        if dbg:
            self.map(os.path.join(dbg, 'map_%s.png' % self.name), ids, rgb, b)

    def map(self, path, ids, rgb, b):
        from PIL import ImageDraw
        g = ORG + (np.arange(1024) + 0.5)
        X, Z = np.meshgrid(g, g)
        d = -self.h(X, Z)
        t = np.clip(d / 6, 0, 1)[..., None]
        im = hexc(0x4FC8C0) * (1 - t) + hexc(0x0C4F86) * t
        for i, k in enumerate(ids):
            if k == 0xFFFF:
                continue
            c = rgb[k]
            c = (c[0::2, 0::2] + c[1::2, 1::2]) / 2
            z, x = (i // 16) * 64, (i % 16) * 64
            m = (d[z:z + 64, x:x + 64] < 0)[..., None]
            im[z:z + 64, x:x + 64] = np.where(m, c, im[z:z + 64, x:x + 64])
        gz, gx = np.gradient(-d)
        im *= np.where(d < 0, np.clip(1 - gx * 0.5 + gz * 0.5, 0.35, 1.5), 1)[..., None]
        p = Image.fromarray((np.clip(im, 0, 1)[::-1] * 255).astype(np.uint8))
        D = ImageDraw.Draw(p)
        q = lambda x, z: (x - ORG, 1024 - (z - ORG))
        D.line([q(*a) for a in self.path] + [q(*self.path[0])], fill=(255, 255, 255))
        for x, z, h, k, s in self.trees:
            a = q(x, z)
            D.point(a, fill=(10, 60, 10))
        for o in self.objs:
            a = q(o[0], o[1])
            D.rectangle([a[0] - 2, a[1] - 2, a[0] + 2, a[1] + 2], fill=(200, 60, 200))
        for x, z, i, s in b:
            a = q(x, z)
            D.ellipse([a[0] - 4, a[1] - 4, a[0] + 4, a[1] + 4], fill=(230, 30, 20) if s < 0 else (250, 220, 20))
        a = q(*self.path[0])
        D.ellipse([a[0] - 6, a[1] - 6, a[0] + 6, a[1] + 6], outline=(255, 255, 255), width=2)
        for c in self.cols:
            D.line([q(c[0], c[1]), q(c[2], c[3])], fill=(255, 0, 255), width=1)
        p.save(path)

    def common(self):
        """the start's arch, the control tower, the relay's pontoon, ramps"""
        x, z, yaw = self.at(0, 0)
        self.obj('arch', x, z, yaw, flags=F_FLOAT)
        for s in (-1, 1):
            a, b, _ = self.at(0, s * 13.5)
            self.col(a, b, a, b, 1.7, 5)
        x, z, yaw = self.at(-7, 24)
        self.obj('pontoon', x, z, yaw + math.pi / 2, flags=F_FLOAT)
        dx, dz = math.sin(yaw) * 2, math.cos(yaw) * 2
        self.col(x - dx, z - dz, x + dx, z + dz, 2.6, 0.6)
        x, z, yaw = self.at(3, -23)
        self.obj('tower', x, z, yaw + math.pi / 2, y=0.0)
        self.col(x, z, x, z, 2.2)

    def ramp(self, i, off):
        x, z, yaw = self.at(i, off)
        self.obj('ramp', x, z, yaw, flags=F_FLOAT)


# ---- the ground's colours ----

SAND, SANDW, SANDD = hexc(0xEBDDB4), hexc(0xC9B482), hexc(0xD9C48E)
GRASS, GRASSD, GRASSY, JUNG, JUNGD = hexc(0x6E9A3E), hexc(0x4C7A30), hexc(0x98A84C), hexc(0x3E7230), hexc(0x24501F)
ROCK, ROCKD, ROCKL = hexc(0x8A7F72), hexc(0x585049), hexc(0xAEA394)
SNOW, SCREE, MOSS = hexc(0xF0F5F8), hexc(0x6C6A68), hexc(0x55703C)
CONC, CONCD = hexc(0xA8A69E), hexc(0x7E7C76)


def mix(a, b, t):
    return a + (b - a) * np.asarray(t)[..., None]


class Coral(Place):
    ISL = [(-150, -60, 118, 46), (120, 120, 74, 16), (250, -110, 62, 12), (-40, 260, 66, 14), (-300, 190, 56, 10), (60, -230, 52, 9),
           (-330, -240, 70, 18), (330, 260, 60, 14), (10, 40, 26, 3), (180, 10, 20, 2.5), (-250, 330, 30, 4), (360, 60, 26, 3)]

    def __init__(self):
        super().__init__(0, 'coral', [(20, -120), (110, -140), (190, -190), (300, -200), (340, -110), (280, -20), (250, 90), (220, 200), (110, 220),
                                      (45, 165), (0, 112), (-65, 128), (-140, 190), (-240, 150), (-310, 60), (-300, -70), (-250, -190), (-140, -220), (-60, -150)], 11)
        X, Z = self.X, self.Z
        w = fbm(X / 70, Z / 70, 0, 4, 3) * 34 + fbm(X / 22, Z / 22, 0, 3, 8) * 9
        f = np.full(X.shape, -1e9)
        pk = np.zeros(X.shape)
        # small cays right beside the course, to one side and the other
        cays = []
        for k, i in enumerate(range(12, len(self.path) - 20, 33)):
            for o in ((1, -1) if k % 2 else (-1, 1)):
                r = (24, 33, 20, 29)[k % 4]
                x, z, _ = self.at(i, o * (r + 27))
                if self.dcourse(x, z) > r + 22 and all(math.hypot(x - q[0], z - q[1]) > r + q[2] + 6 for q in self.ISL + cays):
                    cays.append((x, z, r, 4 + k % 3))
                    break
        self.ISL = self.ISL + cays
        for cx, cz, r, p in self.ISL:
            d = r - np.hypot(X - cx, Z - cz) + w * min(1, r / 60)
            pk = np.where(d > f, p, pk)
            f = np.maximum(f, d)
        f = np.minimum(f, (self.dc - 25) * 0.9 + w * 0.12)
        up = smooth(14, 80, f) ** 1.25
        rough = 0.72 + 0.55 * ridged(X / 90, Z / 90, 0, 4, 21)
        H = np.where(f < 0, np.maximum(f * 0.075, -11) - smooth(-40, -110, f) * 3, f * 0.085)
        H = np.where(f > 0, np.minimum(H, 1.7 + f * 0.012) + up * pk * rough, H)
        # reefs: a wavering floor of sand
        H = H + np.where(f < -8, fbm(X / 40, Z / 40, 5, 3, 31) * 2.4 * smooth(-8, -40, f), 0)
        self.H = np.minimum(H, np.where(f < 0, -0.18, 99))
        self.f = f
        self.things()

    def things(self):
        self.common()
        self.ramp(63, 5)
        self.ramp(176, -6)
        # the village on the big island's shore, by the start
        for a, n in ((0.95, 4), (0.45, 3)):
            c = np.array([-150.0, -60.0])
            d = np.array([math.sin(a + math.pi / 2), math.cos(a + math.pi / 2)])
            r = next(q for q in range(20, 220) if self.h(*(c + d * q)) < 0.1)
            p = c + d * (r - 3)
            if self.dcourse(*(c + d * (r + 8 * n))) > 14:
                self.dock_line(p[0], p[1], a + math.pi / 2, n)
        k = 0
        for cx, cz, r, p in self.ISL[:8] + self.ISL[12:]:
            for a in self.rng.uniform(0, 2 * np.pi, 7):
                d = np.array([math.sin(a), math.cos(a)])
                q = next((q for q in range(8, int(r) + 60) if self.h(cx + d[0] * q, cz + d[1] * q) < 0.55), None)
                if q is None:
                    continue
                x, z = cx + d[0] * (q + 1.5), cz + d[1] * (q + 1.5)
                if self.dcourse(x, z) > 70 or any(math.hypot(x - o[0], z - o[1]) < 13 for o in self.objs):
                    continue
                if k % 5 < 2:
                    self.obj('hut', x, z, a, y=max(0.4, float(self.h(x, z))))
                    self.col(x, z, x, z, 3.0)
                else:
                    self.obj('umbrella', cx + d[0] * (q - 6), cz + d[1] * (q - 6), a)
                k += 1
        for x, z, yaw in ((-5, -60, 0.7), (150, 40, 2.2), (-190, 260, 1.0), (330, 160, 0.3), (120, -60, 2.8)):
            if self.h(x, z) < -1.5 and self.dcourse(x, z) > 16:
                self.obj('velero', x, z, yaw, flags=F_FLOAT)
                self.col(x - math.sin(yaw) * 3.5, z - math.cos(yaw) * 3.5, x + math.sin(yaw) * 3.5, z + math.cos(yaw) * 3.5, 1.6)
        self.obj('velero', 430, -20, 0, flags=F_FLOAT | F_PATH, rad=70, speed=3)
        self.obj('lancha', -420, 60, 0, flags=F_FLOAT | F_PATH, rad=50, speed=9)
        self.obj('pesquero', -420, 380, 0, flags=F_FLOAT | F_PATH, rad=60, speed=4)
        for x, z in ((-60, -20), (180, -100), (-250, 60), (120, 200)):
            self.obj('gull', x, z, 0, y=14, flags=F_PATH, rad=22, speed=8)
        for i, o in ((28, 15), (48, 17), (104, -17), (150, 16), (205, -16)):
            x, z, y = self.at(i, o)
            if self.h(x, z) < 0.3:
                self.obj('rock2', x, z, i, y=-0.6, size=1.0)
                self.col(x, z, x, z, 2.2, 1.6)
        # palms by the beach, the wood above
        near = lambda x, z: 1.0 if self.dcourse(x, z) < 90 else 0.35
        self.scatter(['palm1', 'palm2', 'palm3', 'palm1'], 300, lambda h, s, d: 0.9 < h < 3.6, 4.5, (0.85, 1.2), near)
        self.scatter(['bush', 'flor', 'bush'], 130, lambda h, s, d: 1.5 < h < 9, 3.5, (0.8, 1.4), near)
        self.scatter(['broad', 'broad', 'palm3'], 260, lambda h, s, d: 3.0 < h and s < 1.1, 6.0, (0.8, 1.35), near)

    def colour(self, X, Z):
        h, s = self.h(X, Z), self.slope(X, Z)
        n1, n2 = fbm(X / 9, Z / 9, 0, 4, 40), fbm(X / 2.2, Z / 2.2, 0, 3, 50)
        g = np.random.default_rng(int(X[0, 0] * 7 + Z[0, 0]) & 0xFFFF).normal(size=X.shape)
        c = mix(SAND, SANDD, smooth(-0.2, 0.5, n1 + n2 * 0.6))
        # wind ripples, the wet band and what the tide left
        c = c * (1 + 0.035 * np.sin((X * 0.8 + Z * 0.5 + n1 * 5) * 2.4))[..., None]
        t = h + n1 * 0.12
        c = mix(c, SANDW * 0.86, smooth(0.42, 0.22, t))
        c = mix(c, hexc(0x8C7A4C), 0.55 * smooth(0.07, 0.0, abs(t - 0.62 - n2 * 0.06)) * (n2 > 0.02))
        gr = mix(mix(GRASS, GRASSY, smooth(-0.1, 0.5, n1)), GRASSD, smooth(-0.1, 0.5, -n1 + n2 * 0.4))
        c = mix(c, gr, smooth(1.45, 2.1, h + n1 * 1.1 + n2 * 0.5))
        # the crowns of the wood
        b = perlin(X / 2.4, Z / 2.4, 0, 61) + 0.5 * perlin(X / 1.1, Z / 1.1, 0, 62)
        ju = mix(JUNGD, JUNG * 1.18, smooth(-0.5, 0.6, b))
        c = mix(c, ju, smooth(3.4, 5.4, h + n1 * 3) * smooth(1.6, 1.0, s))
        r = mix(ROCKD, ROCKL, smooth(-0.5, 0.6, fbm(X / 5, (h * 1.6 + Z * 0.3) / 2, 0, 4, 70)))
        c = mix(c, r, smooth(0.85, 1.15, s + n2 * 0.2) * (h > 1.2))
        return c * (1 + 0.030 * g + 0.05 * n2)[..., None]


class Harbour(Place):
    fine = 62

    def __init__(self):
        super().__init__(1, 'puerto', [(-60, -170), (40, -180), (140, -170), (250, -190), (310, -120), (270, -30), (180, 10), (190, 90), (260, 150),
                                       (220, 230), (110, 220), (70, 130), (10, 60), (-80, 70), (-130, 150), (-220, 210), (-310, 160), (-300, 50),
                                       (-220, -20), (-250, -120), (-160, -190)], 23)
        X, Z = self.X, self.Z
        w = fbm(X / 80, Z / 80, 0, 4, 5) * 26
        # the town: a coast to the north and west, quays on the east
        coast = np.maximum(Z - 285 + w, -X - 385 + w * 0.8)
        for cx, cz, r in ((-20, -60, 46), (-160, 45, 30), (150, -85, 34), (320, 60, 34), (-60, -330, 60)):
            coast = np.maximum(coast, r - np.hypot(X - cx, Z - cz) + w * 0.6)
        coast = np.minimum(coast, (self.dc - 24) + w * 0.1)
        quay = np.maximum(rect_in(X, Z, 455, 10, 210, 620), rect_in(X, Z, 90, 330, 300, 100))
        quay = np.maximum(quay, rect_in(X, Z, 115, 85, 34, 90, 0.0))
        quay = np.minimum(quay, self.dc - 18)
        self.quay = quay
        # two breakwaters, of big stones
        br = np.full(X.shape, 1e9)
        self.moles = [[(-120, -262), (40, -262), (200, -268), (330, -250)], [(-400, -160), (-340, -215), (-250, -240)]]
        for m in self.moles:
            for a, b in zip(m, m[1:]):
                br = np.minimum(br, seg_dist(X, Z, a, b))
        self.br = br
        H = np.where(coast < 0, np.maximum(coast * 0.13, -9), coast * 0.09)
        H = np.where(coast > 0, np.minimum(H, 1.8 + coast * 0.03) + smooth(25, 170, coast) * 46 * (0.7 + 0.5 * ridged(X / 110, Z / 110, 0, 4, 9)), H)
        H = np.maximum(H, np.where(quay > -5, np.clip(2.3 + np.minimum(quay, 0) * 1.4, -9, 2.3), -99))
        H = np.where(quay > 0, np.minimum(H, 2.3), H)
        H = np.maximum(H, 2.7 - np.maximum(br - 3.0, 0) * 0.62 + fbm(X / 5, Z / 5, 0, 2, 13) * 0.9 * (br < 14))
        lim = np.where(self.dc < 13, -2.5, 99)
        self.H = np.minimum(H, lim)
        self.things()

    def things(self):
        self.common()
        self.ramp(40, -5)
        self.ramp(150, 6)
        self.obj('faro', 322, -252, 2.4, y=2.2)
        self.col(322, -252, 322, -252, 5)
        # the working quay: cranes over the water, stacks, sheds
        for z in (-150, -60, 60, 160):
            self.obj('crane', 368, z, math.pi)
            for q in (0, 1, 2):
                self.obj('containers', 384 + q * 9, z + 26, 0.0)
                self.paint.append((384 + q * 9, z + 26, 6, 20, 0))
        for z in (-100, 20, 120):
            self.obj('warehouse', 445, z, 0.0)
            self.paint.append((445, z, 30, 26, 0))
        x = 338
        if True:
            self.obj('carguero', x, 0, 0.0, flags=0, y=0.0)
            self.col(x, -33, x, 33, 6.6)
        self.obj('carguero', -60, 262, math.pi / 2, flags=0, y=0.0) if self.dcourse(-60, 262) > 30 else None
        # the town on the hill
        r = self.rng
        k = 0
        for _ in range(3000):
            x, z = r.uniform(-500, 260), r.uniform(-60, 505)
            h = float(self.h(x, z))
            if not (2.0 < h < 34) or self.slope(x, z) > 0.42 or any(math.hypot(x - o[0], z - o[1]) < 12 for o in self.objs) or self.dcourse(x, z) > 190:
                continue
            e = 4
            g = np.array([self.h(x + e, z) - self.h(x - e, z), self.h(x, z + e) - self.h(x, z - e)])
            yaw = math.atan2(-g[0], -g[1])
            self.obj('casa%d' % (1 + k % 3), x, z, yaw, y=h - 0.9)
            self.paint.append((x, z, 7, 9, yaw))
            k += 1
            if k >= 58:
                break
        for x, z, yaw, n in ((-120, 214, math.pi, 4), (-60, 230, math.pi, 4), (-398, 100, math.pi / 2, 4), (-6, -16, 0.2, 3), (107, 38, -math.pi / 2, 2)):
            # from the land out
            for q in range(60):
                if self.h(x, z) > 0.6:
                    break
                x, z = x - math.sin(yaw) * 2, z - math.cos(yaw) * 2
            ex, ez = x + math.sin(yaw) * 8 * n, z + math.cos(yaw) * 8 * n
            if self.dcourse(ex, ez) < 13 or self.h(x, z) < 0.2:
                continue
            self.dock_line(x, z, yaw, n)
            for s, kind in ((-1, 'pesquero'), (1, 'velero')):
                bx, bz = ex - math.sin(yaw) * 8 + math.cos(yaw) * s * 5.5, ez - math.cos(yaw) * 8 - math.sin(yaw) * s * 5.5
                if self.h(bx, bz) < -0.9 and self.dcourse(bx, bz) > 12:
                    self.obj(kind, bx, bz, yaw, flags=F_FLOAT)
                    self.col(bx - math.sin(yaw) * 3.5, bz - math.cos(yaw) * 3.5, bx + math.sin(yaw) * 3.5, bz + math.cos(yaw) * 3.5, 2.0)
        for x, z, yaw in ((60, -110, 1.0), (-250, 90, 2.0), (120, 170, 0.4), (-20, 120, 2.6), (240, 70, 0.1), (-190, -80, 1.2)):
            if self.h(x, z) < -1.2 and self.dcourse(x, z) > 14:
                self.obj('pesquero', x, z, yaw, flags=F_FLOAT)
                self.col(x - math.sin(yaw) * 4, z - math.cos(yaw) * 4, x + math.sin(yaw) * 4, z + math.cos(yaw) * 4, 2.2)
        self.obj('pesquero', 60, -400, 0, flags=F_FLOAT | F_PATH, rad=55, speed=5)
        self.obj('velero', -250, -390, 0, flags=F_FLOAT | F_PATH, rad=50, speed=4)
        self.obj('lancha', 330, -400, 0, flags=F_FLOAT | F_PATH, rad=45, speed=11)
        for x, z in ((-60, -120), (250, -90), (-200, 120), (100, 160), (320, -230)):
            self.obj('gull', x, z, 0, y=13, flags=F_PATH, rad=20, speed=8)
        nq = lambda x, z: 0.0 if rect_in(np.array(x), np.array(z), 455, 10, 214, 624) > -4 or rect_in(np.array(x), np.array(z), 90, 330, 304, 104) > -4 else (1.0 if self.dcourse(x, z) < 110 else 0.4)
        self.scatter(['broad', 'broad', 'pine2'], 330, lambda h, s, d: h > 1.9 and s < 0.9, 6, (0.7, 1.25), nq)
        self.scatter(['bush', 'flor'], 130, lambda h, s, d: 1.2 < h < 12, 4, (0.7, 1.3), nq)

    def colour(self, X, Z):
        h, s = self.h(X, Z), self.slope(X, Z)
        n1, n2 = fbm(X / 10, Z / 10, 0, 4, 41), fbm(X / 2.0, Z / 2.0, 0, 3, 51)
        g = np.random.default_rng(int(X[0, 0] * 7 + Z[0, 0]) & 0xFFFF).normal(size=X.shape)
        c = mix(hexc(0xC8B48A), hexc(0xA8987A), smooth(-0.3, 0.5, n1 + n2 * 0.7))
        c = mix(c, hexc(0x7C6C50), smooth(0.45, 0.2, h + n1 * 0.1))
        gr = mix(mix(hexc(0x7C9A48), hexc(0xA8A05A), smooth(-0.1, 0.4, n1)), hexc(0x55783A), smooth(0, 0.4, -n1 + n2 * 0.4))
        c = mix(c, gr, smooth(1.5, 2.2, h + n1 + n2 * 0.4))
        # paths of earth between the houses
        c = mix(c, hexc(0xB09C74), 0.8 * smooth(0.055, 0.02, abs(fbm(X / 60, Z / 60, 0, 2, 77))) * (h > 2))
        r = mix(ROCKD, ROCKL, smooth(-0.5, 0.6, fbm(X / 5, (h * 1.6 + Z * 0.3) / 2, 0, 4, 71)))
        c = mix(c, r, smooth(0.7, 1.0, s + n2 * 0.2) * (h > 1.0))
        # the moles: blocks, dark and green at the water
        d = np.full(X.shape, 1e9)
        for m in self.moles:
            for a, b in zip(m, m[1:]):
                d = np.minimum(d, seg_dist(X, Z, a, b))
        qx, qz = X / 1.7 + n1 * 0.6, Z / 1.7 + n2 * 0.4
        cell = perlin(np.floor(qx) + 0.5, np.floor(qz) + 0.5, 0.5, 90)
        ed = np.minimum(np.minimum(qx % 1, 1 - qx % 1), np.minimum(qz % 1, 1 - qz % 1))
        st = mix(ROCKD, ROCKL, np.clip(0.5 + cell * 0.8, 0, 1)) * (0.45 + 0.6 * smooth(0.0, 0.16, ed))[..., None]
        st = mix(st, CONC, smooth(1.9, 1.5, d) * 0.9)
        st = mix(st, hexc(0x3A4430), smooth(0.7, 0.2, h))
        c = mix(c, st, smooth(13, 11.5, d))
        # the quays: slabs, joints, stains, a yellow edge
        q = np.maximum(np.maximum(rect_in(X, Z, 455, 10, 210, 620), rect_in(X, Z, 90, 330, 300, 100)), rect_in(X, Z, 115, 85, 34, 90))
        jx, jz = np.minimum(X % 8, 8 - X % 8), np.minimum(Z % 8, 8 - Z % 8)
        k = CONC * (1 + 0.10 * n1 + 0.06 * perlin(np.floor(X / 8) + 0.5, np.floor(Z / 8) + 0.5, 0.5, 5))[..., None]
        k = mix(k, CONCD * 0.7, smooth(0.45, 0.2, np.minimum(jx, jz)) * 0.8)
        k = mix(k, hexc(0x4A4640), 0.6 * smooth(0.22, 0.42, n1))
        k = mix(k, hexc(0xE0B428), ((q > 0.8) & (q < 1.5)) * 0.8)
        k = mix(k, CONCD * 0.72, smooth(0.6, 0.0, q))
        k = mix(k, hexc(0x34402E), smooth(-0.2, -1.2, q))
        c = mix(c, k, (q > -5) * (h < 2.6) * (d > 13))
        return c * (1 + 0.030 * g + 0.05 * n2)[..., None]


class Fjord(Place):
    fine = 33

    def __init__(self):
        super().__init__(2, 'fiordo', [(0, -250), (90, -240), (180, -270), (280, -230), (300, -130), (230, -60), (150, -90), (80, -60), (90, 30),
                                       (190, 70), (280, 130), (260, 230), (150, 260), (50, 210), (-30, 240), (-130, 290), (-230, 240), (-240, 140),
                                       (-160, 80), (-170, -10), (-270, -70), (-290, -170), (-200, -240), (-100, -210)], 37)
        X, Z = self.X, self.Z
        w = fbm(X / 60, Z / 60, 0, 4, 15) * 26 + fbm(X / 20, Z / 20, 0, 3, 16) * 8
        wide = 30 + 34 * smooth(-0.3, 0.5, fbm(X / 170, Z / 170, 0, 2, 17))
        f = self.dc - wide + w * 0.8
        # an open bay in the middle and a mouth to the south
        f = np.minimum(f, np.hypot(X - 10, (Z - 100) * 1.3) - 62 + w)
        f = np.minimum(f, np.maximum(np.abs(X + 20 + w * 1.5) - 60, Z + 250 + w))
        f = np.maximum(f, 17 - np.hypot(X - 30, Z - 118) + w * 0.4)
        f = np.minimum(f, self.dc - 24)
        rg = ridged(X / 120, Z / 120, 0, 5, 19)
        cliff = smooth(3, 34, f) * (26 + 20 * fbm(X / 90, Z / 90, 0, 2, 24)) + smooth(25, 170, f) * 88 * (0.75 + 0.6 * rg)
        H = np.where(f < 0, np.maximum(f * 0.42, -14), np.minimum(f * 0.22, 1.5) + cliff * (0.72 + 0.28 * smooth(-0.3, 0.3, fbm(X / 34, Z / 34, 0, 3, 26))))
        # some coves are low: a meadow by the water
        self.cove = []
        for i, o in ((22, 34), (92, -36), (150, 40), (214, -38), (262, 34)):
            x, z, _ = self.at(i, o)
            m = smooth(42, 14, np.hypot(X - x, Z - z)) * (f > 0)
            H = H * (1 - m) + np.minimum(H, 1.6 + np.maximum(f, 0) * 0.07) * m
            self.cove.append((x, z))
        self.H = H
        self.f = f
        self.things()

    def things(self):
        self.common()
        self.ramp(75, 4)
        self.ramp(190, -5)
        r = self.rng
        for x, z in self.cove:
            g = 0
            for _ in range(200):
                a, b = x + r.uniform(-24, 24), z + r.uniform(-24, 24)
                h = float(self.h(a, b))
                if 1.1 < h < 7 and self.slope(a, b) < 0.45 and all(math.hypot(a - o[0], b - o[1]) > 13 for o in self.objs):
                    i = np.argmin(np.hypot(self.path[:, 0] - a, self.path[:, 1] - b))
                    yaw = math.atan2(self.path[i][0] - a, self.path[i][1] - b)
                    self.obj('cabin', a, b, yaw, y=h - 0.2)
                    self.paint.append((a, b, 6, 7, yaw))
                    if g == 0:
                        dx, dz = math.sin(yaw), math.cos(yaw)
                        q = next((q for q in range(3, 60) if self.h(a + dx * q, b + dz * q) < 0.35), None)
                        if q and self.dcourse(a + dx * (q + 14), b + dz * (q + 14)) > 12:
                            self.dock_line(a + dx * (q - 2), b + dz * (q - 2), yaw, 2)
                    g += 1
                    if g > 2:
                        break
        n = 0
        for _ in range(4000):
            x, z = r.uniform(-400, 400), r.uniform(-420, 400)
            dc = self.dcourse(x, z)
            if self.h(x, z) < -2.5 and 19 < dc < 60 and all(math.hypot(x - o[0], z - o[1]) > 26 for o in self.objs):
                s = r.uniform(0.7, 2.1) * (0.7 if dc < 26 else 1.0)
                self.obj('ice1' if n % 2 else 'ice2', x, z, r.uniform(-3, 3), flags=F_FLOAT, size=s)
                self.col(x, z, x, z, 2.1 * s, 3 * s)
                n += 1
                if n > 22:
                    break
        for i in range(8, len(self.path), 21):
            for o in (22, -22):
                x, z, _ = self.at(i, o)
                if -2.2 < self.h(x, z) < 0.6:
                    s = r.uniform(0.9, 1.6)
                    self.obj('rock1' if i % 2 else 'rock2', x, z, i, y=-0.5, size=s)
                    self.col(x, z, x, z, 2.1 * s, 1.9 * s)
        self.obj('pesquero', -20, 75, 0.8, flags=F_FLOAT)
        self.col(-23, 72, -17, 78, 2.2)
        self.obj('pesquero', 0, -400, 0, flags=F_FLOAT | F_PATH, rad=38, speed=4)
        for x, z in ((40, -200), (200, 30), (-150, 200), (-220, -120)):
            self.obj('gull', x, z, 0, y=20, flags=F_PATH, rad=24, speed=8)
        near = lambda x, z: 1.0 if self.dcourse(x, z) < 110 else 0.25
        self.scatter(['pine1', 'pine2', 'pine1'], 560, lambda h, s, d: 1.4 < h < 52 and s < 1.25, 5, (0.75, 1.25), near)
        self.scatter(['snowpine'], 120, lambda h, s, d: 48 < h < 90 and s < 1.2, 6, (0.7, 1.2), near)
        self.scatter(['bush'], 70, lambda h, s, d: 1.1 < h < 8, 4, (0.6, 1.0), near)

    def colour(self, X, Z):
        h, s = self.h(X, Z), self.slope(X, Z)
        n1, n2 = fbm(X / 11, Z / 11, 0, 4, 42), fbm(X / 2.2, Z / 2.2, 0, 3, 52)
        g = np.random.default_rng(int(X[0, 0] * 7 + Z[0, 0]) & 0xFFFF).normal(size=X.shape)
        # strata: bands that follow the height, broken by the noise
        lay = fbm(X / 26, h / 1.7 + n1 * 1.4, Z / 26, 4, 72)
        c = mix(hexc(0x3E3C40), hexc(0x8C8884), smooth(-0.45, 0.55, lay + n2 * 0.3))
        c = mix(c, hexc(0x6C5A4C), 0.5 * smooth(0.0, 0.5, n1))
        fl = smooth(1.05, 0.65, s + n2 * 0.15)
        c = mix(c, mix(hexc(0x4C6634), hexc(0x7C8448), smooth(-0.2, 0.4, n1)), fl * smooth(1.0, 1.8, h + n1))
        c = mix(c, mix(SCREE, hexc(0x9C968C), smooth(-0.3, 0.4, n2)), smooth(1.5, 0.8, h + n1 * 0.5))
        c = mix(c, hexc(0x26282A), smooth(0.7, 0.25, h + n1 * 0.2))
        sn = smooth(48, 66, h + n1 * 16 - s * 9) * smooth(1.9, 1.3, s)
        c = mix(c, SNOW * (0.94 + 0.06 * n2[..., None]), sn)
        return c * (1 + 0.032 * g * (1 - sn * 0.7) + 0.05 * n2)[..., None]


def sprites(pak):
    ims = {}
    info = json.load(open(os.path.join(SPR, 'sprites.json')))
    allpx = []
    for n in SPRITES:
        a = np.asarray(Image.open(os.path.join(SPR, n + '.png')).convert('RGBA')).astype(float) / 255
        w, h = a.shape[1] // 4 * 4, a.shape[0] // 4 * 4
        a = a[a.shape[0] - h:, (a.shape[1] - w) // 2:][:h, :w]
        lv = [a]
        for _ in range(2):
            p = np.concatenate([lv[-1][..., :3] * lv[-1][..., 3:], lv[-1][..., 3:]], -1)
            p = (p[0::2, 0::2] + p[1::2, 0::2] + p[0::2, 1::2] + p[1::2, 1::2]) / 4
            p[..., :3] /= np.maximum(p[..., 3:], 1e-3)
            lv.append(p)
        ims[n] = lv
        allpx.append(a[a[..., 3] > 0.4][:, :3])
    px = np.concatenate(allpx)
    q = Image.fromarray((px[: len(px) // 64 * 64].reshape(-1, 64, 3) * 255).astype(np.uint8)).quantize(colors=255, method=Image.MEDIANCUT)
    got = np.array(q.getpalette()[:765], np.uint8).reshape(-1, 3)
    pq = Image.new('P', (1, 1))
    pq.putpalette(list(got.reshape(-1)) + [0] * (768 - got.size))
    pal = np.zeros((256, 3), np.uint8)
    pal[1:1 + len(got)] = got
    pak.add('spr_pal', pal)
    for n, lv in ims.items():
        out = b''
        for k, a in enumerate(lv):
            i = np.asarray(Image.fromarray((np.clip(a[..., :3], 0, 1) * 255).astype(np.uint8)).quantize(palette=pq, dither=Image.NONE))
            # the thin leaves of the small sizes: a lower threshold keeps the crown's body
            out += np.where(a[..., 3] > (0.5, 0.42, 0.34)[k], np.minimum(i, 254) + 1, 0).astype(np.uint8).tobytes()
        h, w = lv[0].shape[:2]
        pak.add('spr_' + n, out, w=w, h=h, a=int(info[n]['w'] * 64), b=int(info[n]['h'] * 64))


def one(i):
    from pak import Pak
    p = Pak()
    (Coral, Harbour, Fjord)[i]().write(p)
    return p.e


def build(pak):
    """MJ_PLACES=0 (or 02...) makes only those again and takes the others from
    the last time: each one is ten seconds"""
    import pickle
    import tempfile
    from multiprocessing import Pool
    keep = [os.path.join(tempfile.gettempdir(), 'mj_place_%d_%d.pkl' % (os.getuid(), i)) for i in range(3)]
    want = os.environ.get('MJ_PLACES', '012')
    todo = [i for i in range(3) if str(i) in want or not os.path.exists(keep[i])]
    sprites(pak)
    if todo:
        with Pool(3) as p:
            for i, e in zip(todo, p.map(one, todo)):
                pickle.dump(e, open(keep[i], 'wb'))
    for k in keep:
        pak.e += pickle.load(open(k, 'rb'))
