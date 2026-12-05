"""The pencil Mazmorra's art is drawn with: shaded shapes quantised to ramps.

Every sprite is built from a few dozen solid shapes (capsules for limbs and
bones, ellipsoids for heads and bellies, polygons with a bevel for cloth,
blades and plates). Each shape writes a material and a surface normal into
the sprite; render() then lights every pixel from the upper left, picks the
step of the material's colour ramp that light falls on, and draws the outlines
a pixel artist would: a dark, hue-tinted line round the silhouette and a
thinner one where a part sits in front of another.

So a figure is a pose (a handful of joint angles) and an outfit, and every
frame of an animation is the same figure in another pose: the shading, the
outline and the proportions stay consistent from frame to frame, which is the
part that is hardest to keep by hand.

Everything is deterministic: textures come from hashes of the pixel's place,
never from a random generator, so the same script always draws the same art.
"""
import colorsys
import math

import numpy as np

LIGHT = np.array([-0.55, -0.70, 0.55])
LIGHT = LIGHT / np.linalg.norm(LIGHT)
VIEW = np.array([0.0, 0.0, 1.0])
HALF = (LIGHT + VIEW) / np.linalg.norm(LIGHT + VIEW)


# ---- colour -------------------------------------------------------------

def hexrgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def ramp(base, n=5, spread=0.62, hue_shift=0.06, sat_gain=0.15):
    """A pixel artist's ramp: darker steps drift to blue/violet and gain
    saturation, lighter ones drift to yellow and lose a little of it."""
    if isinstance(base, str):
        base = hexrgb(base)
    r, g, b = [c / 255 for c in base]
    h, l, s = colorsys.rgb_to_hls(r, g, b)
    out = []
    for i in range(n):
        t = (i / (n - 1)) * 2 - 1 if n > 1 else 0      # -1 .. 1, 0 is the base
        hh = h
        # hue drifts toward 0.66 (blue) in the dark and 0.15 (yellow) in light
        target = 0.68 if t < 0 else 0.13
        d = ((target - h + 0.5) % 1.0) - 0.5
        hh = (h + d * abs(t) * hue_shift * 4) % 1.0
        ll = min(0.96, max(0.06, l + t * spread * (0.5 if t > 0 else 0.42)))
        ss = min(1.0, max(0.0, s + (-t) * sat_gain if t < 0 else s - t * sat_gain * 0.8))
        rr, gg, bb = colorsys.hls_to_rgb(hh, ll, ss)
        out.append((int(rr * 255 + .5), int(gg * 255 + .5), int(bb * 255 + .5)))
    return out


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t + .5) for i in range(3))


def darker(c, f=0.5, toward=(20, 12, 40)):
    return mix(c, toward, 1 - f)


class Mat:
    """A material: its ramp, how shiny it is, how much grain it has."""

    def __init__(self, base, n=5, spec=0.0, shine=14, grain=0.0, grain_scale=1.0,
                 ambient=0.30, outline=None, emissive=False, spread=0.62,
                 hue_shift=0.06, cols=None, contour=True, flat=0.0):
        self.ramp = cols if cols else ramp(base, n, spread, hue_shift)
        self.spec = spec
        self.shine = shine
        self.grain = grain
        self.grain_scale = grain_scale
        self.ambient = ambient
        self.outline = outline or darker(self.ramp[0], 0.45)
        self.emissive = emissive       # ignores light: always its top steps
        self.contour = contour
        self.flat = flat               # 0..1: flattens the shading toward the base


def hash2(x, y, seed=0):
    """A deterministic per-pixel value in [0, 1); x and y may be arrays."""
    M = np.uint64(0xFFFFFFFF)
    U = np.uint64
    x = np.asarray(np.asarray(x, np.int64) & 0xFFFFFFFF, np.uint64)
    y = np.asarray(np.asarray(y, np.int64) & 0xFFFFFFFF, np.uint64)
    with np.errstate(over='ignore'):
        h = ((x * U(0x8DA6B343)) ^ (y * U(0xD8163841)) ^ U((seed * 0xCB1AB31F) & 0xFFFFFFFF)) & M
        h = ((h ^ (h >> U(16))) * U(0x7FEB352D)) & M
        h = ((h ^ (h >> U(15))) * U(0x846CA68B)) & M
        h = h ^ (h >> U(16))
    return (h & U(0xFFFF)).astype(np.float64) / 65536.0


def vnoise(w, h, scale, seed=0, ox=0, oy=0):
    """Smooth value noise over a w x h grid, in [0, 1), tileable if w and h
    are multiples of scale... near enough for textures."""
    ys, xs = np.mgrid[0:h, 0:w]
    fx = (xs + ox) / scale
    fy = (ys + oy) / scale
    x0 = np.floor(fx).astype(int)
    y0 = np.floor(fy).astype(int)
    tx = fx - x0
    ty = fy - y0
    tx = tx * tx * (3 - 2 * tx)
    ty = ty * ty * (3 - 2 * ty)
    def hv(a, b):
        return hash2(a, b, seed)
    v00 = hv(x0, y0)
    v10 = hv(x0 + 1, y0)
    v01 = hv(x0, y0 + 1)
    v11 = hv(x0 + 1, y0 + 1)
    return (v00 * (1 - tx) + v10 * tx) * (1 - ty) + (v01 * (1 - tx) + v11 * tx) * ty


# ---- geometry helpers -----------------------------------------------------

def rot(p, ang, c=(0, 0)):
    s, co = math.sin(ang), math.cos(ang)
    x, y = p[0] - c[0], p[1] - c[1]
    return (c[0] + x * co - y * s, c[1] + x * s + y * co)


def polar(origin, ang, length):
    """A point `length` away from origin; ang 0 points down, positive turns
    toward +x (forward, for a figure facing right)."""
    return (origin[0] + math.sin(ang) * length, origin[1] + math.cos(ang) * length)


def lerp(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)


# ---- the sprite -------------------------------------------------------------

# AmoledOS: every sprite is drawn at SCALE of the size P4OS asked for (its
# cell is 32 px; here it is 20, shown x2). The shapes are in design units, so
# the same drawing comes out smaller, with the outline still one pixel.
SCALE = 1.0


class Sprite:
    def __init__(self, w, h, k=1.0):
        """w x h pixels; shapes are given in design units of 1/k pixel, so
        the same drawing can be rendered bigger with finer detail."""
        w = max(1, int(round(w * SCALE)))
        h = max(1, int(round(h * SCALE)))
        k = k * SCALE
        self.w, self.h = w, h
        self.k = k
        ys, xs = np.mgrid[0:h, 0:w]
        self.X = (xs + 0.5) / k
        self.Y = (ys + 0.5) / k
        self.mat = np.full((h, w), -1, int)
        self.N = np.zeros((h, w, 3))
        self.N[..., 2] = 1
        self.grp = np.full((h, w), -1, int)
        self.order = np.full((h, w), -1, int)
        self.bias = np.zeros((h, w))
        self.tex = np.zeros((h, w))
        self.mats = []
        self._matid = {}
        self._n = 0
        self.group = 0
        self.overlay = {}          # (x, y) -> rgba, painted after shading
        self.glow = []             # (x, y, radius, rgb): for the engine's lights

    def _mid(self, m):
        k = id(m)
        if k not in self._matid:
            self._matid[k] = len(self.mats)
            self.mats.append(m)
        return self._matid[k]

    def newgroup(self):
        self.group += 1
        return self.group

    def _write(self, mask, nx, ny, nz, m, bias=0.0, tex=None, grp=None):
        if not mask.any():
            return
        mid = self._mid(m)
        self._n += 1
        self.mat[mask] = mid
        n = np.stack([nx, ny, nz], -1)
        n = n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)
        self.N[mask] = n[mask]
        self.grp[mask] = self.group if grp is None else grp
        self.order[mask] = self._n
        self.bias[mask] = bias if np.isscalar(bias) else bias[mask]
        if tex is not None:
            self.tex[mask] = tex[mask] if not np.isscalar(tex) else tex
        else:
            self.tex[mask] = 0

    # Capsule between a and b with radii ra, rb: round cross-section.
    def capsule(self, a, b, ra, rb, m, bias=0.0, round_=1.0, tex=None, grp=None, clip=None):
        ax, ay = a
        bx, by = b
        dx, dy = bx - ax, by - ay
        L2 = dx * dx + dy * dy
        if L2 < 1e-9:
            t = np.zeros_like(self.X)
        else:
            t = np.clip(((self.X - ax) * dx + (self.Y - ay) * dy) / L2, 0, 1)
        cx = ax + t * dx
        cy = ay + t * dy
        r = ra + (rb - ra) * t
        ox = self.X - cx
        oy = self.Y - cy
        d2 = ox * ox + oy * oy
        mask = d2 <= r * r
        if clip is not None:
            mask &= clip
        rr = np.maximum(r, 1e-3)
        nx = ox / rr * round_
        ny = oy / rr * round_
        nz = np.sqrt(np.maximum(0, 1 - d2 / (rr * rr))) + (1 - round_)
        self._write(mask, nx, ny, nz, m, bias, tex, grp)
        return mask

    def ellipse(self, c, rx, ry, m, ang=0.0, bias=0.0, round_=1.0, tex=None, grp=None,
                clip=None, nz_boost=0.0):
        cx, cy = c
        x = self.X - cx
        y = self.Y - cy
        s, co = math.sin(-ang), math.cos(-ang)
        u = (x * co - y * s) / rx
        v = (x * s + y * co) / ry
        d2 = u * u + v * v
        mask = d2 <= 1
        if clip is not None:
            mask &= clip
        s2, c2 = math.sin(ang), math.cos(ang)
        nu = u * round_
        nv = v * round_
        nx = nu * c2 - nv * s2
        ny = nu * s2 + nv * c2
        nz = np.sqrt(np.maximum(0, 1 - d2)) + (1 - round_) + nz_boost
        self._write(mask, nx, ny, nz, m, bias, tex, grp)
        return mask

    def disc(self, c, r, m, **kw):
        return self.ellipse(c, r, r, m, **kw)

    def poly_mask(self, pts):
        n = len(pts)
        inside = np.zeros((self.h, self.w), bool)
        X, Y = self.X, self.Y
        j = n - 1
        for i in range(n):
            xi, yi = pts[i]
            xj, yj = pts[j]
            cond = ((yi > Y) != (yj > Y))
            with np.errstate(divide='ignore', invalid='ignore'):
                xint = (xj - xi) * (Y - yi) / (yj - yi + 1e-12) + xi
            inside ^= cond & (X < xint)
            j = i
        return inside

    def edge_dist(self, pts):
        d = np.full((self.h, self.w), 1e9)
        gx = np.zeros((self.h, self.w))
        gy = np.zeros((self.h, self.w))
        n = len(pts)
        for i in range(n):
            ax, ay = pts[i]
            bx, by = pts[(i + 1) % n]
            dx, dy = bx - ax, by - ay
            L2 = dx * dx + dy * dy + 1e-12
            t = np.clip(((self.X - ax) * dx + (self.Y - ay) * dy) / L2, 0, 1)
            ox = self.X - (ax + t * dx)
            oy = self.Y - (ay + t * dy)
            dd = np.sqrt(ox * ox + oy * oy)
            closer = dd < d
            d = np.where(closer, dd, d)
            gx = np.where(closer, ox, gx)
            gy = np.where(closer, oy, gy)
        return d, gx, gy

    def poly(self, pts, m, bevel=2.0, normal=(0, 0, 1), bias=0.0, tex=None, grp=None,
             clip=None, curve=0.0, curve_axis=None):
        """A polygon with a rounded bevel along its edges. `curve` bends the
        whole face like a cylinder around `curve_axis` (a point and a
        direction), for skirts, capes and tabards."""
        mask = self.poly_mask(pts)
        if clip is not None:
            mask &= clip
        if not mask.any():
            return mask
        d, gx, gy = self.edge_dist(pts)
        nb = np.array(normal, float)
        nb = nb / np.linalg.norm(nb)
        nx = np.full((self.h, self.w), nb[0])
        ny = np.full((self.h, self.w), nb[1])
        nz = np.full((self.h, self.w), nb[2])
        if curve and curve_axis is not None:
            (cx, cy), (ux, uy) = curve_axis
            # signed distance across the axis, normalised by the half width
            px = -(uy)
            py = ux
            s = ((self.X - cx) * px + (self.Y - cy) * py) / curve
            s = np.clip(s, -0.95, 0.95)
            nx = nx + s * px
            ny = ny + s * py
            nz = nz * np.sqrt(1 - s * s)
        if bevel > 0:
            k = np.clip(1 - d / bevel, 0, 1) ** 1.5
            gl = np.maximum(np.sqrt(gx * gx + gy * gy), 1e-6)
            # gx, gy point from the edge to the pixel: the bevel leans out
            nx = nx - gx / gl * k * 0.9
            ny = ny - gy / gl * k * 0.9
        self._write(mask, nx, ny, nz, m, bias, tex, grp)
        return mask

    def rect(self, x, y, w, h, m, **kw):
        return self.poly([(x, y), (x + w, y), (x + w, y + h), (x, y + h)], m, **kw)

    def line(self, a, b, m, width=1.0, **kw):
        return self.capsule(a, b, width / 2, width / 2, m, round_=0.3, **kw)

    def px(self, x, y, rgb, a=255):
        """A pixel painted over the shaded result (eyes, glints, studs)."""
        x, y = int(x * self.k), int(y * self.k)
        if 0 <= x < self.w and 0 <= y < self.h:
            self.overlay[(x, y)] = (rgb[0], rgb[1], rgb[2], a)

    def erase(self, mask):
        self.mat[mask] = -1
        self.grp[mask] = -1
        self.order[mask] = -1

    # ---- shading ------------------------------------------------------------

    def emissive_mask(self):
        """Pixels that glow: emissive materials and bright painted dots."""
        m = np.zeros((self.h, self.w), bool)
        for mid, mat in enumerate(self.mats):
            if mat.emissive:
                m |= self.mat == mid
        for (x, y), c in self.overlay.items():
            if c[0] + c[1] + c[2] > 520 or max(c[:3]) - min(c[:3]) > 150 and max(c[:3]) > 200:
                m[y, x] = True
        return m

    def render(self, outline=True, inner=True, light=None, rim=None, levels_bias=0.0):
        L = LIGHT if light is None else light
        H, W = self.h, self.w
        out = np.zeros((H, W, 4), np.uint8)
        idx = np.full((H, W), -1, int)
        inside = self.mat >= 0
        for mid, m in enumerate(self.mats):
            sel = self.mat == mid
            if not sel.any():
                continue
            n = self.N[sel]
            diff = np.clip(n @ L, 0, 1)
            if m.flat:
                diff = diff * (1 - m.flat) + 0.55 * m.flat
            v = m.ambient + (1 - m.ambient) * diff
            if m.spec:
                sp = np.clip(n @ HALF, 0, 1) ** m.shine
                v = v + m.spec * sp
            if rim is not None:
                v = v + rim[1] * np.clip(n @ rim[0], 0, 1) ** 2
            v = v + self.bias[sel] + self.tex[sel] + levels_bias
            nr = len(m.ramp)
            if m.emissive:
                k = np.clip((v * nr).astype(int), nr // 2, nr - 1)
            else:
                k = np.clip(np.floor(v * nr).astype(int), 0, nr - 1)
            idx[sel] = k
            cols = np.array(m.ramp, np.uint8)
            out[sel, :3] = cols[k]
            out[sel, 3] = 255
        # inner contour: a pixel whose neighbour belongs to a part drawn in
        # front of it (another group) gets darker, two steps down its ramp.
        if inner:
            darken = np.zeros((H, W), bool)
            for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
                o2 = np.roll(np.roll(self.order, dy, 0), dx, 1)
                g2 = np.roll(np.roll(self.grp, dy, 0), dx, 1)
                valid = np.ones((H, W), bool)
                if dy == 1: valid[0, :] = False
                if dy == -1: valid[-1, :] = False
                if dx == 1: valid[:, 0] = False
                if dx == -1: valid[:, -1] = False
                darken |= valid & inside & (o2 > self.order) & (g2 != self.grp) & (g2 >= 0)
            for mid, m in enumerate(self.mats):
                if not m.contour:
                    continue
                sel = darken & (self.mat == mid)
                if sel.any():
                    k = np.maximum(idx[sel] - 2, 0)
                    cols = np.array(m.ramp, np.uint8)
                    c = cols[k].astype(int)
                    c = (c * 0.78).astype(np.uint8)
                    out[sel, :3] = c
        # outline round the silhouette: tinted by the material it borders.
        if outline:
            ol = np.zeros((H, W, 3), int)
            has = np.zeros((H, W), bool)
            for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                m2 = np.roll(np.roll(self.mat, dy, 0), dx, 1)
                valid = np.ones((H, W), bool)
                if dy == 1: valid[0, :] = False
                if dy == -1: valid[-1, :] = False
                if dx == 1: valid[:, 0] = False
                if dx == -1: valid[:, -1] = False
                cand = valid & (~inside) & (m2 >= 0) & (~has)
                if cand.any():
                    oc = np.array([self.mats[i].outline for i in range(len(self.mats))], int)
                    ol[cand] = oc[m2[cand]]
                    has |= cand
            out[has, :3] = ol[has].astype(np.uint8)
            out[has, 3] = 255
        for (x, y), c in self.overlay.items():
            out[y, x] = c
        return out


def flip(img):
    return img[:, ::-1].copy()


def to_image(arr):
    from PIL import Image
    return Image.fromarray(arr, 'RGBA')


def sheet(frames, cols=None, scale=1, bg=None):
    """Frames side by side (rows of `cols`), optionally scaled up, for looking."""
    from PIL import Image
    cols = cols or len(frames)
    h, w = frames[0].shape[:2]
    rows = (len(frames) + cols - 1) // cols
    im = Image.new('RGBA', (w * cols, h * rows), bg or (0, 0, 0, 0))
    for i, f in enumerate(frames):
        im.paste(to_image(f), ((i % cols) * w, (i // cols) * h))
    if scale != 1:
        im = im.resize((im.width * scale, im.height * scale), Image.NEAREST)
    return im
