#!/usr/bin/env python3
"""Criaturas' art: ten creatures, their eggs and the essence, as palette maps.

Every creature is drawn with Lumbre's pencil (apps/lumbre/tools/px.py):
solid shapes with a surface normal, lit from the upper left and quantised to
six steps of a ramp. Each is rendered at the size it is shown, never scaled
up on the watch: 64 and 48 pixels (adult and young) for the nests, 128 and
96 for the creature's page. The silhouette is anti-aliased from a drawing
four times finer, and the eyes are round, with a glint.

What this script keeps is not the colour but WHICH colour, so that the watch
can paint any body with any element's palette (a "Griffin of embers" is the
griffin's map with the phoenix's colours). A pixel is one byte:

    bits 0-4   index into a 32-entry palette:
               0            transparent
               1 + s*6 + k  slot s (0 body, 1 second, 2 accent, 3 glow), step k
               25 + s       the outline round a part of slot s
               29, 30, 31   eye glint, pupil, glowing eye
    bits 5-7   alpha, 0..7 (the anti-aliased edge)

and the maps are run-length coded: (count, byte) pairs. The palettes are
generated here too, from four base colours per element, with px.ramp().

    python3 apps/criaturas/tools/gen_art.py            # writes main/cr_art_data.c
    python3 apps/criaturas/tools/gen_art.py --preview out.png

Deterministic: the same script always writes the same file.
"""
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'lumbre', 'tools'))
import px  # noqa: E402
from px import Mat, Sprite  # noqa: E402

AW = 32          # design box of a creature, in design units
NSTEP = 6        # steps of each ramp
SS = 4           # supersampling of the silhouette
# k (pixels per design unit) of each map: nests and creature page
SIZES = {'s': (2.0, 1.5), 'l': (4.0, 3.0)}         # (adult, young)
EGG_W, EGG_H = 20, 24
EGG_K = (1.0, 2.0, 4.0)
ESS_W = 14
ESS_K = (2.0, 3.0, 5.0)

# ---- palettes ------------------------------------------------------------------
# ---- palettes ------------------------------------------------------------------
# The element of each species: body, second, accent, glow.
ELEMENTS = [
    ('brasa',    ['#D8402A', '#F08A24', '#FFC83A', '#FFF0A0']),   # phoenix
    ('jade',     ['#2FA864', '#1E7F86', '#D6E68C', '#A8FFD0']),   # dragon
    ('luna',     ['#ECE6F6', '#A495E0', '#6F7DFF', '#C8D8FF']),   # kitsune
    ('oro',      ['#D29A3C', '#F2E8D2', '#F0B020', '#FFF0A0']),   # griffin
    ('aurora',   ['#F6ECF6', '#F08CC8', '#7ED4F2', '#FFF0A0']),   # unicorn
    ('abismo',   ['#7A3CB8', '#4A2E96', '#F07AC8', '#8AF0FF']),   # kraken
    ('marea',    ['#2AA69E', '#1C6894', '#A8F0D0', '#D8FFF0']),   # hydra
    ('sombra',   ['#7A6A80', '#2E2438', '#D83848', '#FF8898']),   # manticore
    ('ponzona',  ['#A8B828', '#5A7020', '#F0DC58', '#D8FF40']),   # basilisk
    ('escarcha', ['#E6F0FF', '#98BCE8', '#4C78C0', '#C8F4FF']),   # yeti
]


N_PAL = 32
I_OUT, I_GLINT, I_PUPIL, I_GLOW = 25, 29, 30, 31


def palettes():
    out = []
    for _, bases in ELEMENTS:
        pal = [(0, 0, 0)] * N_PAL
        for s, b in enumerate(bases):
            r = px.ramp(b, NSTEP, spread=0.70)
            for k in range(NSTEP):
                pal[1 + s * NSTEP + k] = r[k]
            pal[I_OUT + s] = px.darker(r[0], 0.40)
        pal[I_GLINT] = (255, 255, 250)
        pal[I_PUPIL] = (18, 12, 28)
        pal[I_GLOW] = px.ramp(bases[3], NSTEP, spread=0.70)[NSTEP - 1]
        out.append(pal)
    return out


# ---- drawing ---------------------------------------------------------------------

def mats(spec=(0.0, 0.0, 0.0, 0.0), ambient=0.32, emissive=(False, False, False, True),
         grain=(0, 0, 0, 0)):
    """Four materials, one per slot. The ramp is only a placeholder: the
    index map is what is kept."""
    out = []
    for s in range(4):
        m = Mat('#808080', n=5, spec=spec[s], ambient=ambient, emissive=emissive[s],
                grain=grain[s])
        m.slot = s
        out.append(m)
    return out


class Art(Sprite):
    def __init__(self, w, h, k):
        super().__init__(w, h, k)
        self.eyes = []          # (x, y, code) in design units: 25 glint, 26 pupil, 27 glow

    def eye(self, x, y, code=26):
        self.eyes.append((x, y, code))


def _shift(a, dy, dx, fill):
    """a moved by (dy, dx), without wrapping round."""
    out = np.full_like(a, fill)
    H, W = a.shape
    ys = slice(max(dy, 0), H + min(dy, 0))
    yd = slice(max(-dy, 0), H + min(-dy, 0))
    xs = slice(max(dx, 0), W + min(dx, 0))
    xd = slice(max(-dx, 0), W + min(-dx, 0))
    out[ys, xs] = a[yd, xd]
    return out


def shade(s):
    """slot and ramp step of every pixel inside, px.Sprite.render()'s light."""
    H, W = s.h, s.w
    slot = np.full((H, W), -1, int)
    step = np.zeros((H, W), int)
    for mid, m in enumerate(s.mats):
        sel = s.mat == mid
        if not sel.any():
            continue
        n = s.N[sel]
        v = m.ambient + (1 - m.ambient) * np.clip(n @ px.LIGHT, 0, 1)
        if m.spec:
            v = v + m.spec * np.clip(n @ px.HALF, 0, 1) ** m.shine
        v = v + s.bias[sel] + s.tex[sel]
        if m.emissive:
            k = np.clip((v * NSTEP).astype(int), NSTEP // 2, NSTEP - 1)
        else:
            k = np.clip(np.floor(v * NSTEP).astype(int), 0, NSTEP - 1)
        slot[sel] = m.slot
        step[sel] = k
    # where a part lies in front of another, the one behind darkens
    inside = s.mat >= 0
    dark = np.zeros((H, W), bool)
    for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
        o2 = _shift(s.order, dy, dx, -1)
        g2 = _shift(s.grp, dy, dx, -1)
        dark |= inside & (o2 > s.order) & (g2 != s.grp) & (g2 >= 0)
    step[dark] = np.maximum(step[dark] - 2, 0)
    return slot, step


def build(fn, kw, frame, k):
    w = int(round(AW * k))
    s = Art(w, w, k)
    fn(s, mats(**kw), frame)
    s.eyes = [e for e in s.eyes if e[2]]
    return s


def render(draw_fn, k, eyes=True):
    """draw_fn(k) -> Art. The map: palette index and alpha per pixel."""
    s = draw_fn(k)
    slot, step = shade(s)
    H, W = s.h, s.w
    inside = slot >= 0
    hi = draw_fn(k * SS)
    m = np.zeros((H * SS, W * SS))
    mh = (hi.mat >= 0).astype(float)
    m[:min(H * SS, mh.shape[0]), :min(W * SS, mh.shape[1])] = mh[:H * SS, :W * SS]
    # the outline is a band one target pixel wide round the silhouette
    d = m.copy()
    r = int(SS * 0.9)
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy <= r * r:
                d = np.maximum(d, _shift(m, dy, dx, 0.0))
    cov_in = m.reshape(H, SS, W, SS).mean((1, 3))
    cov_ol = d.reshape(H, SS, W, SS).mean((1, 3))
    near = slot.copy()
    for _ in range(3):
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            n2 = _shift(near, dy, dx, -1)
            near = np.where(near < 0, n2, near)
    idx = np.zeros((H, W), int)
    alpha = np.zeros((H, W), int)
    body = inside & (cov_in >= 0.5)
    idx[body] = 1 + slot[body] * NSTEP + step[body]
    alpha[body] = 7
    edge = (~body) & (cov_ol > 0.04)
    ns = np.where(near >= 0, near, 0)
    idx[edge] = I_OUT + ns[edge]
    alpha[edge] = np.clip(np.round(cov_ol[edge] * 1.15 * 7), 1, 7).astype(int)
    if eyes:
        for (ex, ey, code) in s.eyes:
            cx, cy = ex * k, ey * k
            if code == 25:
                rr, ii = max(0.5, 0.26 * k), I_GLINT
                cx -= 0.15 * k
                cy += 0.35 * k
            else:
                rr, ii = 0.78 * k, (I_GLOW if code == 27 else I_PUPIL)
            if k < 1.6:
                rr = max(rr, 0.5)
            for y in range(int(cy - rr - 1), int(cy + rr + 2)):
                for x in range(int(cx - rr - 1), int(cx + rr + 2)):
                    if 0 <= x < W and 0 <= y < H and idx[y, x]:
                        if math.hypot(x + 0.5 - cx - 0.5, y + 0.5 - cy - 0.5) <= rr + 0.15:
                            idx[y, x] = ii
    return (idx | (alpha << 5)).astype(np.uint8)


def beast_map(i, frame, k):
    name, fn, kw = SPECIES[i]
    return render(lambda kk: build(fn, kw, frame, kk), k)


def egg_draw(k):
    s = Art(int(round(EGG_W * k)), int(round(EGG_H * k)), k)
    b, w, a, g = mats(ambient=0.36)
    s.newgroup()
    s.ellipse((10, 13), 8.2, 10.2, b, bias=0.05)
    s.newgroup()
    clip = s.mat >= 0
    for x, y, r in ((6.5, 9, 2.0), (12.5, 7, 1.5), (13, 15, 2.4), (6.8, 17.5, 1.6), (9.8, 12.4, 1.1)):
        s.disc((x, y), r, w, clip=clip)
    return s


def ess_draw(k):
    w = int(round(ESS_W * k))
    s = Art(w, w, k)
    b, wm, a, g = mats()
    s.newgroup()
    s.poly([(7, 0.6), (9.0, 5.0), (13.4, 7), (9.0, 9.0), (7, 13.4), (5.0, 9.0), (0.6, 7),
            (5.0, 5.0)], a, bevel=1.6)
    return s



def P(cx, cy, r, a):
    return (cx + r * math.cos(a), cy + r * math.sin(a))


# Each creature: fn(s, M, f) draws frame f (0 idle, 1 action) into s with the
# four slot materials M. Design units: a 32 x 32 box, facing right, feet on
# y = 30.

def fenix(s, M, f):
    b, w, a, g = M
    s.newgroup()
    # tail: three flame feathers fanning back and up
    sw = 0.25 if f else 0.0
    for i, (ang, ln) in enumerate(((2.55 + sw, 12), (2.95 + sw, 13), (3.35 + sw, 10))):
        tip = P(10, 22, ln, ang)
        mid = P(10, 22, ln * 0.55, ang + 0.25)
        s.poly([(10, 20.5), mid, tip, P(10, 22, ln * 0.6, ang - 0.2), (10, 24)], a, bevel=1.2)
        s.disc(tip, 1.3, g)
    s.newgroup()
    s.ellipse((15.5, 21.5), 7.2, 6.4, b)
    s.ellipse((17.5, 24), 4.2, 3.6, a, bias=0.05)
    s.newgroup()
    s.disc((20.5, 13.5), 5.6, b)
    # crest
    s.newgroup()
    for i, (x0, ang) in enumerate(((18.0, -2.2), (19.8, -1.95), (21.6, -1.7))):
        tip = P(x0, 9, 5.2 - i * 0.6, ang - (0.2 if f else 0))
        s.capsule((x0, 9.2), tip, 1.1, 0.6, a)
        s.disc(tip, 0.9, g)
    s.newgroup()
    s.poly([(24.6, 12.2), (28.6, 13.9), (24.6, 15.6)], a, bevel=0.8)
    # legs
    s.newgroup()
    s.capsule((14.5, 26.5), (14, 30), 0.8, 0.7, a)
    s.capsule((18, 26.5), (18.5, 30), 0.8, 0.7, a)
    # wing
    s.newgroup()
    if f:
        s.poly([(12, 19), (7, 9), (11, 11), (13.5, 7.5), (15.5, 12), (17, 18.5)], w, bevel=1.4)
    else:
        s.ellipse((13.2, 21), 5.4, 3.6, w, ang=-0.35)
        s.ellipse((10.5, 22.8), 2.6, 1.6, a, ang=-0.4)
    s.eye(22, 12.6, 26)
    s.eye(22, 11.6, 25)


def dragon(s, M, f):
    b, w, a, g = M
    # far wing
    s.newgroup()
    up = 3.5 if f else 0
    s.poly([(13, 17), (5, 6 - up), (8.5, 10 - up), (3, 13 - up * 0.6), (9, 15), (12, 20)], w, bevel=1.2)
    # tail
    s.newgroup()
    s.capsule((10, 25), (4.5, 26.5), 3.2, 1.6, b)
    s.capsule((4.5, 26.5), (2, 22.5), 1.6, 1.0, b)
    s.poly([(2.2, 23.5), (0.3, 19.8), (3.6, 21.2)], a, bevel=0.6)
    s.newgroup()
    s.ellipse((15, 22), 7.2, 6.6, b)
    s.ellipse((17.2, 24.2), 3.9, 4.2, a, bias=0.05)
    # back spikes
    s.newgroup()
    for x, y in ((10, 16.4), (12.5, 15.2)):
        s.poly([(x - 1.2, y + 1), (x, y - 2), (x + 1.2, y + 1)], a, bevel=0.5)
    # head
    s.newgroup()
    s.disc((20.5, 13.5), 5.4, b)
    s.ellipse((25, 15.4), 3.6, 2.6, b)
    s.newgroup()
    s.capsule((18.2, 9.5), (15.5, 4.5), 1.2, 0.5, a)
    s.capsule((21.5, 9.0), (21, 4.0), 1.2, 0.5, a)
    # legs
    s.newgroup()
    s.capsule((13, 27), (12.5, 30), 1.6, 1.3, b)
    s.capsule((18.5, 27), (19, 30), 1.6, 1.3, b)
    # near wing, small
    s.newgroup()
    s.poly([(14, 18), (9, 12 - up), (12, 13.5 - up), (10.5, 16.5 - up * 0.5), (15.5, 20)], w, bevel=1.0)
    s.eye(22, 12.6, 26)
    s.eye(22, 11.6, 25)
    s.eye(27.2, 14.8, 26)


def kitsune(s, M, f):
    b, w, a, g = M
    # tails: three, fanning behind
    sw = 0.3 if f else 0.0
    for i, ang in enumerate((-2.0 + sw, -2.5 + sw * 0.6, -2.95 + sw * 0.3)):
        s.newgroup()
        base = (10.5, 24)
        mid = P(base[0], base[1], 7, ang + 0.25)
        tip = P(base[0], base[1], 12.5, ang)
        s.capsule(base, mid, 2.2, 3.0, b)
        s.capsule(mid, tip, 3.0, 1.6, b)
        s.disc(tip, 2.2, a)
        s.disc(P(tip[0], tip[1], 1.2, ang), 1.1, g)
    s.newgroup()
    s.ellipse((15, 22.5), 6, 7, b)
    s.ellipse((17, 23.5), 3.4, 5, w, bias=0.1)
    # legs
    s.newgroup()
    s.capsule((14, 27), (13.5, 30), 1.3, 1.2, b)
    s.capsule((18, 27), (18.5, 30), 1.3, 1.2, b)
    # head
    s.newgroup()
    s.disc((20, 14), 5.2, b)
    s.poly([(22, 12.5), (28.5, 15.2), (22.5, 17.6)], b, bevel=1.4)
    # ears
    s.newgroup()
    s.poly([(16, 10.5), (15.2, 3.2), (20.2, 8.6)], b, bevel=0.8)
    s.poly([(21, 9.2), (23.6, 3.0), (24.4, 11.0)], b, bevel=0.8)
    s.newgroup()
    s.poly([(16.8, 9.6), (16.3, 5.2), (19.0, 8.6)], w, bevel=0.4)
    s.poly([(22.0, 9.2), (23.5, 5.2), (23.8, 10.0)], w, bevel=0.4)
    s.eye(21.6, 13.2, 26)
    s.eye(28.2, 15.0, 26)
    # marks on the cheek, glowing
    s.eye(19.0, 15.6, 27)


def grifo(s, M, f):
    b, w, a, g = M
    # tail with tuft
    s.newgroup()
    s.capsule((8.5, 24), (3.5, 19), 1.0, 0.8, b)
    s.disc((3.2, 18), 2.0, w)
    # far wing
    s.newgroup()
    up = 4 if f else 0
    s.poly([(13, 17), (7, 6 - up), (11, 8 - up), (14.5, 6 - up), (17, 15)], w, bevel=1.2, bias=-0.1)
    # body (lion)
    s.newgroup()
    s.ellipse((14, 22.5), 7.8, 5.8, b)
    s.newgroup()
    s.capsule((10, 26), (9.5, 30), 1.6, 1.4, b)
    s.capsule((17.5, 26), (18, 30), 1.6, 1.4, b)
    s.capsule((8.5, 25.5), (7.0, 30), 1.4, 1.2, b, bias=-0.15)
    # chest feathers and head (eagle)
    s.newgroup()
    s.ellipse((19.5, 20), 4.2, 5, w)
    s.disc((21, 13), 5.2, w)
    s.newgroup()
    s.poly([(24.5, 11.2), (29.5, 13.2), (28.6, 16.4), (25.5, 15.8), (24.4, 15)], a, bevel=1.0)
    # ear tufts
    s.newgroup()
    s.poly([(17.5, 10), (15.2, 5.6), (19.5, 8.6)], w, bevel=0.6)
    # near wing
    s.newgroup()
    s.poly([(12, 19), (5.5, 12 - up * 0.8), (8.5, 12.5 - up * 0.8), (7.5, 15.5 - up * 0.4),
            (11, 15.5), (16.5, 22)], w, bevel=1.1)
    s.eye(22.6, 12.2, 26)
    s.eye(22.6, 11.2, 25)


def unicornio(s, M, f):
    b, w, a, g = M
    # tail
    sw = 1.5 if f else 0
    s.newgroup()
    s.capsule((6.5, 19), (3.5 - sw, 24), 1.8, 1.2, w)
    s.capsule((6.0, 20), (4.6 - sw, 27.5), 1.4, 0.9, a)
    # legs, far
    s.newgroup()
    s.capsule((9, 24), (8.6, 30), 1.3, 1.2, b, bias=-0.15)
    s.capsule((17, 24), (17.6, 30), 1.3, 1.2, b, bias=-0.15)
    # body
    s.newgroup()
    s.ellipse((13, 20.5), 7.5, 5.2, b)
    s.newgroup()
    s.capsule((11, 24), (11.2, 30), 1.4, 1.3, b)
    s.capsule((19, 24), (19.6, 30), 1.4, 1.3, b)
    s.ellipse((11.2, 29.8), 1.6, 0.9, w)
    s.ellipse((19.6, 29.8), 1.6, 0.9, w)
    # neck and head
    s.newgroup()
    hy = -1 if f else 0
    s.capsule((18, 18), (21, 12 + hy), 3.4, 3.0, b)
    s.ellipse((22.5, 10.5 + hy), 4.6, 3.8, b)
    s.ellipse((26, 12.2 + hy), 2.8, 2.4, b)
    s.newgroup()
    s.poly([(19.5, 7.5 + hy), (19.8, 3.8 + hy), (21.8, 7.2 + hy)], b, bevel=0.5)
    # horn
    s.newgroup()
    s.capsule((23.2, 7.2 + hy), (26.4, 0.6 + hy), 1.2, 0.3, g)
    # mane
    s.newgroup()
    for i, (x, y) in enumerate(((19.6, 8.0), (18.3, 11.0), (16.8, 14.0), (15.4, 16.6))):
        s.disc((x - 0.6, y + hy * (1 - i / 4)), 2.0, w if i % 2 == 0 else a)
    s.eye(23.6, 10.0 + hy, 26)
    s.eye(23.6, 9.0 + hy, 25)


def kraken(s, M, f):
    b, w, a, g = M
    # tentacles
    for i, x in enumerate((8.5, 12, 15.5, 19, 22.5)):
        s.newgroup()
        ph = (i + (1 if f else 0)) % 2
        dx = (1.6 if ph else -1.6)
        y0 = 19
        s.capsule((x, y0), (x + dx, y0 + 5), 2.3, 1.8, b if i % 2 else w, bias=-0.05 * (i % 2))
        s.capsule((x + dx, y0 + 5), (x - dx * 0.4, y0 + 9.5), 1.8, 1.1, b if i % 2 else w)
        s.disc((x - dx * 0.4 + dx * 0.9, y0 + 10), 1.1, b if i % 2 else w)
        s.eye(x + dx * 0.5 + 0.8, y0 + 6, 27 if i == 2 else 0)
    s.newgroup()
    s.ellipse((15.5, 13), 8.6, 8.2, b)
    s.newgroup()
    for x, y, r in ((11, 9, 1.3), (14.5, 6.5, 1.0), (19.5, 8.0, 1.2), (21.5, 12.5, 0.9)):
        s.disc((x, y), r, a)
    # big eyes
    s.newgroup()
    s.disc((12.5, 15), 1.9, w, bias=0.6)
    s.disc((19, 15), 1.9, w, bias=0.6)
    s.eye(13, 15, 26)
    s.eye(19.5, 15, 26)
    s.eye(12.2, 14.2, 25)
    s.eye(18.7, 14.2, 25)


def hidra(s, M, f):
    b, w, a, g = M
    heads = ((6.5, 10.5), (15.5, 6.0), (24.0, 10.5))
    lift = (0, 0, 0) if not f else (-1.5, 1.0, -1.5)
    # tail
    s.newgroup()
    s.capsule((9, 27), (3, 28.5), 2.4, 1.0, b)
    s.newgroup()
    s.ellipse((15, 24.5), 8.2, 5.4, b)
    s.ellipse((16, 26), 5, 3, a, bias=0.05)
    for i, (hx, hy) in enumerate(heads):
        hy += lift[i]
        s.newgroup()
        base = (11 + i * 4, 21)
        mid = ((base[0] + hx) / 2 + (1.2 if i == 1 else 0), (base[1] + hy) / 2 + 1)
        s.capsule(base, mid, 2.4, 1.9, b)
        s.capsule(mid, (hx, hy + 2), 1.9, 1.7, b)
        s.newgroup()
        s.ellipse((hx + 0.6, hy), 3.0, 2.5, b)
        s.ellipse((hx + 2.8, hy + 0.6), 1.8, 1.4, b)
        s.poly([(hx - 2.2, hy - 1), (hx - 1.0, hy - 4.2), (hx + 0.6, hy - 1.6)], w, bevel=0.5)
        s.eye(hx + 1.4, hy - 0.6, 26)
    s.newgroup()
    s.ellipse((12.5, 31), 1.8, 1.0, b)
    s.ellipse((19, 31), 1.8, 1.0, b)


def manticora(s, M, f):
    b, w, a, g = M
    # scorpion tail over the back
    s.newgroup()
    pts = [(8, 23), (4.5, 17), (5, 10.5), (9.5, 6.5), (14.5, 6.0)]
    if f:
        pts = [(8, 23), (4.5, 17), (6, 10), (11, 7.5), (16.5, 9.0)]
    for i in range(len(pts) - 1):
        s.capsule(pts[i], pts[i + 1], 1.9 - i * 0.25, 1.7 - i * 0.25, b)
        s.disc(pts[i + 1], 1.6 - i * 0.2, b)
    tx, ty = pts[-1]
    s.newgroup()
    s.poly([(tx - 0.8, ty - 1.4), (tx + 3.6, ty + (1.0 if not f else 2.0)), (tx - 0.4, ty + 1.2)], a, bevel=0.6)
    s.disc((tx, ty), 1.3, a)
    # body
    s.newgroup()
    s.ellipse((13.5, 22.5), 7.6, 5.6, b)
    s.newgroup()
    s.capsule((9.5, 26), (9, 30), 1.6, 1.4, b)
    s.capsule((17, 26), (17.5, 30), 1.6, 1.4, b)
    # mane and face
    s.newgroup()
    for k in range(8):
        ang = -2.9 + k * 0.62
        s.disc(P(20, 15, 4.6, ang), 2.2, w)
    s.disc((20, 15), 5.0, w)
    s.newgroup()
    s.disc((21.8, 15.6), 3.6, b, bias=0.2)
    s.ellipse((24.4, 17), 1.9, 1.5, b, bias=0.2)
    s.eye(22.6, 14.4, 27)
    s.eye(25.2, 16.4, 26)


def basilisco(s, M, f):
    b, w, a, g = M
    # tail coiling back
    s.newgroup()
    s.capsule((9, 26), (4.5, 27.5), 3.2, 2.2, b)
    s.capsule((4.5, 27.5), (2.2, 23.5), 2.2, 1.4, b)
    s.capsule((2.2, 23.5), (4.4, 20.6), 1.4, 0.8, b)
    s.newgroup()
    s.ellipse((14.5, 24), 7.5, 5.2, b)
    s.ellipse((16.5, 26.2), 4.5, 2.6, a, bias=0.1)
    # back ridge
    s.newgroup()
    for x, y in ((9, 19.6), (11.5, 18.8), (14, 18.6)):
        s.poly([(x - 1.2, y + 1), (x - 0.2, y - 2.2), (x + 1.2, y + 1)], w, bevel=0.5)
    s.newgroup()
    s.capsule((12.5, 28), (12, 30.5), 1.4, 1.2, b)
    s.capsule((18.5, 28), (19, 30.5), 1.4, 1.2, b)
    # head, low and long
    s.newgroup()
    s.capsule((19, 21), (22.5, 16.5), 3.2, 3.0, b)
    s.ellipse((23.5, 15), 4.6, 3.6, b)
    s.ellipse((27.2, 16.2), 2.6, 2.0, b)
    # crest, a rooster's
    s.newgroup()
    up = 1.2 if f else 0
    for i, (x, h) in enumerate(((20.0, 4.0), (22.2, 5.2), (24.4, 4.2))):
        s.poly([(x - 1.3, 12.4), (x - 0.4, 12.4 - h - up), (x + 1.3, 12.2)], a, bevel=0.5)
    if f:
        s.newgroup()
        s.capsule((29.4, 17.2), (31.2, 18.4), 0.45, 0.35, a)
    s.eye(24.8, 14.2, 27)
    s.eye(24.8, 13.4, 27)


def yeti(s, M, f):
    b, w, a, g = M
    s.newgroup()
    # feet
    s.ellipse((12.2, 29.6), 3.0, 1.6, a)
    s.ellipse((20.2, 29.6), 3.0, 1.6, a)
    s.newgroup()
    s.ellipse((16, 20.5), 9.2, 9.2, b)
    s.newgroup()
    # arm, far
    s.capsule((8.5, 18), (6.0, 26), 2.6, 2.3, b, bias=-0.1)
    # horns
    s.newgroup()
    s.capsule((12.2, 10.4), (9.6, 6.0), 1.3, 0.8, w)
    s.capsule((9.6, 6.0), (11.0, 4.0), 0.8, 0.5, w)
    s.capsule((20.0, 10.4), (22.8, 6.2), 1.3, 0.8, w)
    s.capsule((22.8, 6.2), (21.6, 4.0), 0.8, 0.5, w)
    s.newgroup()
    s.ellipse((17.5, 16), 5, 4.4, a, bias=0.05)
    s.newgroup()
    s.ellipse((17.5, 19), 2.2, 1.2, b, bias=-0.4)
    # arm, near: waving in frame 1
    s.newgroup()
    if f:
        s.capsule((23.5, 19), (27.5, 11.5), 2.6, 2.3, b)
        s.disc((27.8, 10.6), 2.4, a)
    else:
        s.capsule((23.5, 19), (26.0, 26.5), 2.6, 2.3, b)
        s.disc((26.2, 27.2), 2.3, a)
    s.eye(15.6, 15.2, 26)
    s.eye(19.4, 15.2, 26)
    s.eye(15.2, 14.6, 25)
    s.eye(19.0, 14.6, 25)


SPECIES = [
    ('fenix', fenix, dict(emissive=(False, False, True, True))),
    ('dragon', dragon, dict(spec=(0.15, 0, 0, 0))),
    ('kitsune', kitsune, dict(emissive=(False, False, True, True))),
    ('grifo', grifo, dict()),
    ('unicornio', unicornio, dict(spec=(0.1, 0, 0, 0.3))),
    ('kraken', kraken, dict(spec=(0.25, 0.2, 0, 0))),
    ('hidra', hidra, dict(spec=(0.2, 0, 0, 0))),
    ('manticora', manticora, dict()),
    ('basilisco', basilisco, dict(spec=(0.15, 0, 0, 0))),
    ('yeti', yeti, dict(ambient=0.40)),
]


# ---- output ---------------------------------------------------------------------

def rgb565(c):
    r, g, b = c
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def rle(a):
    flat = a.flatten().tolist()
    out = []
    i = 0
    while i < len(flat):
        v = flat[i]
        n = 1
        while i + n < len(flat) and flat[i + n] == v and n < 255:
            n += 1
        out += [n, v]
        i += n
    return out


def all_maps():
    """(name, map) in the order cr_art.c indexes them."""
    maps = []
    for sz in ('s', 'l'):
        for adult in (0, 1):
            k = SIZES[sz][0 if adult else 1]
            for i in range(len(SPECIES)):
                for f in (0, 1):
                    maps.append((f'{sz} {"adult" if adult else "young"} {SPECIES[i][0]} {f}',
                                 beast_map(i, f, k)))
    for k in EGG_K:
        maps.append((f'egg x{k:g}', render(egg_draw, k, eyes=False)))
    for k in ESS_K:
        maps.append((f'essence x{k:g}', render(ess_draw, k, eyes=False)))
    return maps


def emit(path, maps, pals):
    L = ['/* Generated by apps/criaturas/tools/gen_art.py - do not edit. */',
         '#include "cr_art.h"', '']
    data, index = [], []
    for name, a in maps:
        h, w = a.shape
        index.append((w, h, len(data), name))
        data += rle(a)
    L.append(f'const uint8_t CR_RLE[{len(data)}] = {{')
    for i in range(0, len(data), 24):
        L.append('    ' + ','.join(str(v) for v in data[i:i + 24]) + ',')
    L.append('};')
    L.append('')
    L.append(f'const cr_map_t CR_MAPS[{len(index)}] = {{')
    for w, h, off, name in index:
        L.append(f'    {{ {w}, {h}, {off} }},   /* {name} */')
    L.append('};')
    L.append('')
    L.append('const uint16_t CR_PAL[CR_SPECIES][CR_PAL_N] = {')
    for p in pals:
        L.append('    {' + ','.join(f'0x{rgb565(c):04X}' for c in p) + '},')
    L.append('};')
    L.append('')
    L.append('const uint32_t CR_PAL_RGB[CR_SPECIES][4] = {')
    for _, bases in ELEMENTS:
        L.append('    {' + ','.join('0x' + b.lstrip('#') for b in bases) + '},')
    L.append('};')
    with open(path, 'w') as fh:
        fh.write('\n'.join(L) + '\n')
    return len(data)


def colorize(a, pal, blink=False):
    h, w = a.shape
    out = np.zeros((h, w, 4), np.uint8)
    for y in range(h):
        for x in range(w):
            v = int(a[y, x])
            i, al = v & 31, v >> 5
            if not al:
                continue
            if blink and i >= I_GLINT:
                i = 2
            out[y, x, :3] = pal[i]
            out[y, x, 3] = al * 255 // 7
    return out


def main():
    pals = palettes()
    if len(sys.argv) > 2 and sys.argv[1] == '--preview':
        from PIL import Image
        n = len(SPECIES)
        rows = []
        for i in range(n):
            bg = tuple(int(ELEMENTS[i][1][1][j:j + 2], 16) * 22 // 100 for j in (1, 3, 5)) + (255,)
            row = Image.new('RGBA', (140 * 6, 136), bg)
            cells = [colorize(beast_map(i, 0, 4.0), pals[i]), colorize(beast_map(i, 1, 4.0), pals[i]),
                     colorize(beast_map(i, 0, 3.0), pals[i]), colorize(beast_map(i, 0, 2.0), pals[i]),
                     colorize(beast_map(i, 0, 4.0), pals[(i + 3) % n]),
                     colorize(render(egg_draw, 4.0, eyes=False), pals[i])]
            for c, cell in enumerate(cells):
                im = Image.fromarray(cell)
                row.alpha_composite(im, (c * 140 + (140 - im.width) // 2, 132 - im.height))
            rows.append(row)
        sheet = Image.new('RGBA', (rows[0].width, 136 * n), (0, 0, 0, 255))
        for j, r in enumerate(rows):
            sheet.alpha_composite(r, (0, j * 136))
        sheet.save(sys.argv[2])
        print('preview', sys.argv[2])
        return
    out = os.path.join(HERE, '..', 'main', 'cr_art_data.c')
    n = emit(out, all_maps(), pals)
    print('wrote', os.path.normpath(out), f'({n} bytes of maps)')


if __name__ == '__main__':
    main()
