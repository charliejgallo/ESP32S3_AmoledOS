"""The dungeon's tiles: floors, walls and their faces, drawn as height maps.

A tile is a 32 x 32 height map (stones, the grout between them, cracks,
chips) plus a material per pixel. The light of px.py falls on it, so a floor
and a figure standing on it are lit the same way, and every material steps
through its own ramp. The engine multiplies the result by its lights: these
are the colours in a plain, even light.

Walls are seen from the front (three-quarter view): a wall whose south side
is open shows its face, 32 px of masonry with the cap's lip on top; any
other wall shows its top, with a rim along every side that meets the floor
(16 variants, one per combination of open sides).
"""
import math

import numpy as np

import px
from px import Mat, hash2, vnoise

T = int(round(32 * px.SCALE))


def S(v):
    """A length of the 32 px design in this T."""
    return v * T / 32.0


def shade_height(Hm, mid, mats, light=None, tex=None, ao=0.0, flat_n=False):
    """Lights a height map. mid[y,x] picks a material of `mats`, -1 is empty."""
    L = px.LIGHT if light is None else light
    h, w = Hm.shape
    gx = (np.roll(Hm, -1, 1) - np.roll(Hm, 1, 1)) * 0.5
    gy = (np.roll(Hm, -1, 0) - np.roll(Hm, 1, 0)) * 0.5
    n = np.stack([-gx, -gy, np.ones_like(Hm)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    out = np.zeros((h, w, 4), np.uint8)
    # cavity: a pixel lower than its surroundings is darker
    blur = (np.roll(Hm, 1, 0) + np.roll(Hm, -1, 0) + np.roll(Hm, 1, 1) + np.roll(Hm, -1, 1)
            + np.roll(np.roll(Hm, 1, 0), 1, 1) + np.roll(np.roll(Hm, -1, 0), -1, 1)
            + np.roll(np.roll(Hm, 1, 0), -1, 1) + np.roll(np.roll(Hm, -1, 0), 1, 1)) / 8
    cav = np.clip((Hm - blur) * ao, -0.4, 0.2)
    for i, m in enumerate(mats):
        sel = mid == i
        if not sel.any():
            continue
        d = np.clip(n[sel] @ L, 0, 1)
        v = m.ambient + (1 - m.ambient) * d
        if m.spec:
            v = v + m.spec * np.clip(n[sel] @ px.HALF, 0, 1) ** m.shine
        v = v + cav[sel]
        if tex is not None:
            v = v + tex[sel]
        k = np.clip(np.floor(v * len(m.ramp)).astype(int), 0, len(m.ramp) - 1)
        out[sel, :3] = np.array(m.ramp, np.uint8)[k]
        out[sel, 3] = 255
    return out


def noise(w, h, scale, seed, amp=1.0, ox=0, oy=0):
    return (vnoise(w, h, scale, seed, ox, oy) - 0.5) * 2 * amp


def stones(w, h, rows, seed, jitter=3, mortar=1.2, bevel=2.5, bump=0.5, cols_per_row=2,
           offset=True, depth=2.2):
    """A wall or floor of stones: returns the height map and a stone id per
    pixel (to tint stones apart). Stones are rounded at their edges."""
    Hm = np.zeros((h, w))
    sid = np.zeros((h, w), int)
    ys, xs = np.mgrid[0:h, 0:w]
    edge = np.full((h, w), 99.0)
    rh = h / rows
    for r in range(rows):
        y0 = r * rh
        y1 = (r + 1) * rh
        n = cols_per_row
        sw = w / n
        off = (sw / 2 if (offset and r % 2) else 0) + (hash2(r, 7, seed) - 0.5) * jitter
        for c in range(-1, n + 1):
            x0 = c * sw + off + (hash2(r, c, seed + 1) - 0.5) * jitter
            x1 = (c + 1) * sw + off + (hash2(r, c + 1, seed + 1) - 0.5) * jitter
            inside = (xs + 0.5 >= x0) & (xs + 0.5 < x1) & (ys + 0.5 >= y0) & (ys + 0.5 < y1)
            if not inside.any():
                continue
            d = np.minimum.reduce([xs + 0.5 - x0, x1 - xs - 0.5, ys + 0.5 - y0, y1 - ys - 0.5])
            edge = np.where(inside, d, edge)
            sid = np.where(inside, (r * 17 + c * 5 + seed) % 97, sid)
    prof = np.clip((edge - mortar) / bevel, 0, 1)
    prof = np.sqrt(prof)
    Hm = prof * depth
    Hm = Hm + noise(w, h, 5, seed + 3, bump) * (prof > 0)
    return Hm, sid, edge


def flagstones(w, h, n, seed, mortar=1.0, bevel=2.2, depth=2.0, bump=0.35, wrap=True):
    """Irregular flagstones: a Voronoi of n jittered points, wrapped so the
    tile repeats without a seam. Returns height, stone id and the distance
    to the nearest joint."""
    r = np.random.RandomState(seed)
    g = int(math.ceil(math.sqrt(n)))
    pts = []
    for i in range(g):
        for j in range(g):
            if len(pts) >= n:
                break
            pts.append(((i + 0.5 + r.uniform(-0.38, 0.38)) * w / g,
                        (j + 0.5 + r.uniform(-0.38, 0.38)) * h / g))
    ys, xs = np.mgrid[0:h, 0:w]
    X = xs + 0.5
    Y = ys + 0.5
    d1 = np.full((h, w), 1e9)
    d2 = np.full((h, w), 1e9)
    sid = np.zeros((h, w), int)
    offs = [(ox, oy) for ox in (-w, 0, w) for oy in (-h, 0, h)] if wrap else [(0, 0)]
    for k, (px_, py_) in enumerate(pts):
        for ox, oy in offs:
            dx = X - (px_ + ox)
            dy = Y - (py_ + oy)
            d = np.sqrt(dx * dx + dy * dy * 1.15)
            closer = d < d1
            d2 = np.where(closer, d1, np.minimum(d2, d))
            sid = np.where(closer, k, sid)
            d1 = np.where(closer, d, d1)
    edge = (d2 - d1) * 0.5
    prof = np.sqrt(np.clip((edge - mortar) / bevel, 0, 1))
    Hm = prof * depth + noise(w, h, 4, seed + 3, bump) * (prof > 0)
    return Hm, sid + seed * 0, edge


def cracks(Hm, seed, n=2, length=12, depth=1.6, w=None, h=None):
    """A few random-walk cracks cut into the height map."""
    w = w or T
    h = h or T
    length = max(3, int(round(S(length))))
    r = np.random.RandomState(seed)
    for _ in range(n):
        x, y = r.uniform(S(4), w - S(4)), r.uniform(S(4), h - S(4))
        a = r.uniform(0, 2 * math.pi)
        for _ in range(length):
            xi, yi = int(x) % w, int(y) % h
            Hm[yi, xi] -= depth
            a += r.uniform(-0.8, 0.8)
            x += math.cos(a)
            y += math.sin(a)
    return Hm


# ---- the themes' materials --------------------------------------------------

class Theme:
    def __init__(self, name, floor, floor2, wall, wall_top, grout, moss=None, accent=None, cobbles=False, rough=False, stain=None):
        self.name = name
        self.cobbles = cobbles
        self.rough = rough
        self.stain = stain
        self.floor = floor
        self.floor2 = floor2
        self.wall = wall
        self.wall_top = wall_top
        self.grout = grout
        self.moss = moss
        self.accent = accent


CRYPT = Theme('crypt',
              floor=Mat('#4e4b58', n=6, ambient=0.32, spread=0.5),
              floor2=Mat('#55504c', n=6, ambient=0.32, spread=0.5),
              wall=Mat('#55506a', n=6, ambient=0.18, spread=0.62),
              wall_top=Mat('#17141f', n=4, ambient=0.4, spread=0.3),
              grout=Mat('#2e2a36', n=3, ambient=0.5, spread=0.3),
              moss=Mat('#4f6a3a', n=4, ambient=0.35))

CAVES = Theme('caves',
              floor=Mat('#4a4256', n=6, ambient=0.3, spread=0.55),
              floor2=Mat('#3e4a52', n=6, ambient=0.3, spread=0.55),
              wall=Mat('#4a3e5c', n=6, ambient=0.2, spread=0.62),
              wall_top=Mat('#15111c', n=4, ambient=0.4, spread=0.3),
              grout=Mat('#26202e', n=3, ambient=0.5, spread=0.3),
              moss=Mat('#3a7a6a', n=4, ambient=0.35), cobbles=True, rough=True)

FLOODED = Theme('flooded',
                floor=Mat('#4a5a5a', n=6, ambient=0.32, spread=0.5),
                floor2=Mat('#52584e', n=6, ambient=0.32, spread=0.5),
                wall=Mat('#4e6266', n=6, ambient=0.2, spread=0.6),
                wall_top=Mat('#121a20', n=4, ambient=0.4, spread=0.3),
                grout=Mat('#243032', n=3, ambient=0.5, spread=0.3),
                moss=Mat('#4a7a3a', n=4, ambient=0.35),
                stain=Mat('#3a5040', n=5, ambient=0.25, spread=0.5))

FORGE = Theme('forge',
              floor=Mat('#45403e', n=6, ambient=0.3, spread=0.5),
              floor2=Mat('#3e3a3c', n=6, ambient=0.3, spread=0.5),
              wall=Mat('#4a3c3a', n=6, ambient=0.2, spread=0.6),
              wall_top=Mat('#18110f', n=4, ambient=0.4, spread=0.3),
              grout=Mat('#221a18', n=3, ambient=0.5, spread=0.3), cobbles=True)

THEMES = [CRYPT, CAVES, FLOODED, FORGE]


def liquid(kind, frame, v=0):
    """Water or lava, opaque, 4 frames that loop. Water: a dark green-blue
    depth with the floor's stones faint under it, moving ripples and glints.
    Lava: a dark crust floating on a bright flow."""
    seed = 900 + v * 5
    ys, xs = np.mgrid[0:T, 0:T]
    ph = frame / 4 * 2 * math.pi
    out = np.zeros((T, T, 4), np.uint8)
    out[..., 3] = 255
    if kind == 'water':
        deep = np.array([18, 44, 58], float)
        mid_ = np.array([30, 76, 88], float)
        hi = np.array([110, 180, 190], float)
        n1 = vnoise(T, T, S(8), seed)
        base = deep + (mid_ - deep) * n1[..., None] * 0.9
        # caustic-like ripples: two travelling waves, wrapped so tiles join
        # wavy horizontal ripple lines drifting down, wrapped so tiles join
        X = xs / T * 2 * math.pi
        Y = ys / T * 2 * math.pi
        wav = np.sin(Y * 3 + np.sin(X * 2 + ph) * 0.9 - ph) * 0.6 + np.sin(Y * 5 - X + ph * 2) * 0.4
        brk = vnoise(T, T, S(5), seed + 1, ox=frame * S(3)) > 0.35
        band = ((wav > 0.78) & brk).astype(float) * 0.6 + ((wav > 0.93) & brk).astype(float) * 0.4
        col = base + (hi - base) * band[..., None] * 0.55
        # dither the two-tone steps a little so the ripples read as pixels
        out[..., :3] = np.clip(col, 0, 255).astype(np.uint8)
    else:
        n1 = vnoise(T, T, S(7), seed, ox=frame * S(2), oy=frame * S(1))
        n2 = vnoise(T, T, S(3), seed + 3, ox=-frame * S(3))
        crust = (n1 * 0.7 + n2 * 0.3)
        hot = np.array([255, 150, 50], float)
        glow = np.array([255, 230, 140], float)
        dark = np.array([60, 20, 18], float)
        c = np.where((crust > 0.58)[..., None], dark + (crust[..., None] - 0.58) * 60,
                     hot + (glow - hot) * np.clip((0.45 - crust) * 3, 0, 1)[..., None])
        edge = (crust > 0.52) & (crust <= 0.58)
        c[edge] = (200, 70, 30)
        out[..., :3] = np.clip(c, 0, 255).astype(np.uint8)
    return out


def theme_tiles(th):
    """Every tile of a theme, in the order the engine expects:
    0-5 floors, 6-9 wall faces, 10-25 wall tops by mask."""
    out = [floor_tile(th, v) for v in range(6)]
    out += [wall_face(th, v) for v in range(4)]
    out += [wall_top(th, m, m) for m in range(16)]
    return out


def floor_tile(th, v):
    """Carved slabs, two rows of two with the joints offset, worn at the
    corners; a crack or a chip on some, moss in the joints of a few."""
    seed = 100 + v * 13
    if th.cobbles:
        Hm, sid, edge = flagstones(T, T, 8 if T >= 28 else 5, seed, mortar=0.6, bevel=S(1.8), depth=1.6, bump=0.3)
    else:
        # one big slab, or the slab cut in two or in four, all on the grid
        rows, cols = [(1, 1), (2, 2), (1, 1), (2, 1), (1, 1), (2, 2)][v % 6]
        Hm, sid, edge = stones(T, T, rows, seed, jitter=0, mortar=0.6, bevel=S(2.2), bump=0.15,
                               cols_per_row=cols, offset=False, depth=1.3)
        wear = vnoise(T, T, S(5), seed + 11)
        Hm = Hm - (wear > 0.7) * (edge < S(3)) * 0.5
    if v % 3 == 1:
        Hm = cracks(Hm, seed, n=1, length=12, depth=1.0)
    if v % 4 == 3:
        Hm = cracks(Hm, seed + 5, n=2, length=6, depth=1.0)
    pits = vnoise(T, T, max(1.0, S(1.6)), seed + 7) > 0.9
    Hm = Hm - pits * 0.5
    mid = np.where(edge <= 0.7, 2, np.where((sid + v) % 4 == 0, 1, 0))
    if not th.cobbles:
        # an inlaid border a few pixels in from the joint, on the big slabs
        inlay = (edge > S(3.6)) & (edge < S(3.6) + 1) & (rows == 1)
        Hm = Hm - inlay * 0.35
    mats = [th.floor, th.floor2, th.grout]
    tint = hash2(sid, v, 1) - 0.5
    tex = noise(T, T, S(3), seed + 9, 0.04) + noise(T, T, max(1.0, S(1.3)), seed + 10, 0.03) + tint * 0.1
    if th.name == 'forge':
        out = shade_height(Hm, mid, mats, tex=tex, ao=0.7)
        if v == 5:
            # an iron grate over a glowing pit
            ys, xs = np.mgrid[0:T, 0:T]
            a0, a1 = int(round(S(5))), T - int(round(S(5)))
            pitch = 3 if T < 28 else 5
            inner = (xs >= a0) & (xs < a1) & (ys >= a0) & (ys < a1)
            bars = inner & (((xs - a0) % pitch) < (1 if pitch == 3 else 2))
            frame = inner & ((xs == a0) | (xs == a1 - 1) | (ys == a0) | (ys == a1 - 1))
            glow = inner & ~bars
            g = np.clip(1 - np.hypot(xs - T / 2, ys - T / 2) / S(14), 0, 1)
            out[glow, 0] = (90 + 150 * g[glow]).astype(np.uint8)
            out[glow, 1] = (30 + 70 * g[glow]).astype(np.uint8)
            out[glow, 2] = (20 + 20 * g[glow]).astype(np.uint8)
            out[bars | frame, :3] = (58, 54, 60)
            out[(bars | frame) & (xs % pitch == 0), :3] = (92, 88, 96)
        else:
            em = (edge < 0.7) & (vnoise(T, T, S(4), seed + 4) > 0.62)
            out[em, :3] = (200, 80, 30)
        return out
    if th.moss is not None and v % (5 if th.name != 'flooded' else 2) == (4 if th.name != 'flooded' else 1):
        m = (vnoise(T, T, S(6), seed + 2) > 0.55) & (edge < S(2.0))
        mid = np.where(m, len(mats), mid)
        mats = mats + [th.moss]
    return shade_height(Hm, mid, mats, tex=tex, ao=0.7)


def wall_face(th, v):
    """T px of masonry; the top LIP px are the lip of the cap stone."""
    seed = 300 + v * 7
    L = max(3, int(round(S(5))))
    if th.rough:
        Hm, sid, edge = flagstones(T, T - L, 6 if T >= 28 else 4, seed, mortar=0.5, bevel=S(2.6), depth=2.6, bump=0.6)
        Hm = Hm + noise(T, T - L, S(3), seed + 2, 0.5)
    else:
        Hm, sid, edge = stones(T, T - L, 3 if T >= 28 else 2, seed, jitter=S(7), mortar=0.7, bevel=S(1.6), bump=0.5,
                               cols_per_row=2, depth=2.2)
    chips = (vnoise(T, T - L, S(2), seed + 8) > 0.8) & (edge < S(2.5))
    Hm = Hm - chips * 1.2
    if v % 3 == 2:
        Hm = cracks(Hm, seed, n=1, length=9, w=T, h=T - L)
    full = np.zeros((T, T))
    full[L:] = Hm
    mid = np.full((T, T), 0)
    e = np.full((T, T), 9.0)
    e[L:] = edge
    mid[e <= 0.75] = 2
    # the cap's lip: a band lit from above, darker under its overhang
    full[:L] = 2.6 + noise(T, L, S(4), seed + 1, 0.3)
    full[L - 1, :] = 1.2
    mid[:L] = 1
    tex = noise(T, T, S(4), seed + 3, 0.05)
    tex[L:] += (hash2(sid, 9, 2) - 0.5) * 0.22
    # the bottom gets darker toward the floor (soot, damp)
    nb = max(3, int(round(S(8))))
    tex[T - nb:] -= np.linspace(0, 0.12, nb)[:, None]
    mats = [th.wall, th.wall_top, th.grout]
    if th.stain is not None:
        # a tide line and algae from the water below
        st = (np.arange(T)[:, None] > S(20) + noise(T, T, S(4), seed + 6, S(2.0))) & (mid != 1)
        mid = np.where(st, len(mats), mid)
        mats = mats + [th.stain]
    if th.moss is not None and v % 4 == 3:
        m = (vnoise(T, T, S(5), seed + 4) > 0.6) & (np.arange(T)[:, None] > S(18))
        mid = np.where(m & (mid != 1), len(mats), mid)
        mats = mats + [th.moss]
    # the face is vertical: its light comes more from the front-left
    face_light = np.array([-0.5, -0.35, 0.8])
    face_light /= np.linalg.norm(face_light)
    out = shade_height(full, mid, mats, light=face_light, tex=tex, ao=0.9)
    # a dark line where the cap overhangs the face
    out[L, :, :3] = (out[L, :, :3] * 0.55).astype(np.uint8)
    return out


def wall_top(th, mask, v=0):
    """The top of a wall from above: dark rubble with a lit rim on each side
    that borders an open cell. mask bits: 1 north, 2 east, 4 south, 8 west."""
    seed = 500 + v
    Hm = noise(T, T, S(9), seed, 0.12) - (hash2(*np.mgrid[0:T, 0:T][::-1], seed) > 0.93) * 0.5
    sid = np.zeros((T, T), int)
    mid = np.zeros((T, T), int)
    rim = np.zeros((T, T), bool)
    ys, xs = np.mgrid[0:T, 0:T]
    w = 2 if T < 28 else 3
    if mask & 1: rim |= ys < w
    if mask & 2: rim |= xs >= T - w
    if mask & 4: rim |= ys >= T - w
    if mask & 8: rim |= xs < w
    Hm = np.where(rim, 1.8, Hm)
    mid[rim] = 1
    out = shade_height(Hm, mid, [th.wall_top, th.wall], ao=0.6)
    # the rim's inner edge: a dark line
    inner = np.zeros((T, T), bool)
    if mask & 1: inner |= ys == w
    if mask & 2: inner |= xs == T - w - 1
    if mask & 4: inner |= ys == T - w - 1
    if mask & 8: inner |= xs == w
    inner &= ~rim
    out[inner, :3] = (out[inner, :3] * 0.6).astype(np.uint8)
    return out


if __name__ == '__main__':
    import sys
    from PIL import Image
    th = CRYPT
    tiles = [floor_tile(th, v) for v in range(6)] + [wall_face(th, v) for v in range(4)] + \
            [wall_top(th, m) for m in (0, 4, 5, 15)]
    im = px.sheet(tiles, cols=7, scale=4)
    im.save(sys.argv[1] if len(sys.argv) > 1 else '/tmp/tiles.png')
