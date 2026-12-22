"""
MAREJADA - the skies: a 360 degree panorama each, 1536 x 208, RGB565 in the
panel's order, from 45.4 degrees up to 3.3 under the horizon (row 194), and
the light that goes with it (256 bytes of floats: struct sky_rec in
mj_world.c). The clouds are noise on a plane overhead, lit from the sun.
"""
import struct

import numpy as np

from noise import fbm, perlin, rgb565, ridged, smooth

W, H, HOR = 1536, 208, 194
PPR = W / (2 * np.pi)

c = lambda h: np.array([(h >> 16) & 255, (h >> 8) & 255, h & 255]) / 255.0

SKIES = {
    # name: sun azimuth, elevation (degrees), colours: zenith, mid, horizon, sun light, ambient, fog,
    #       cloud lit, cloud dark, cover, fog metres, deep, shallow, glint
    'day': dict(az=38, el=40, zen=c(0x1F5FB4), mid=c(0x5B9FDB), hor=c(0xC4DEEE), sun=c(0xFFF4DC), amb=c(0x9FBBD6),
                fog=c(0xBBD6E6), lit=c(0xFFFFFF), dark=c(0x8FA6BE), cover=0.02, far=560, deep=c(0x06425F), shal=c(0x36C4B8), glint=0.55),
    'dusk': dict(az=20, el=9, zen=c(0x2B3A6E), mid=c(0xB0688A), hor=c(0xFFB46A), sun=c(0xFFB060), amb=c(0x8A7090),
                 fog=c(0xE09A74), lit=c(0xFFC48A), dark=c(0x6A4A6E), cover=0.06, far=520, deep=c(0x1C2C48), shal=c(0x5E8C8C), glint=1.0),
    'grey': dict(az=-60, el=30, zen=c(0x4A5866), mid=c(0x76848F), hor=c(0xA9B4BA), sun=c(0xA8AEB2), amb=c(0x8A98A4),
                 fog=c(0x9BA7AE), lit=c(0xB9C2C8), dark=c(0x4E5964), cover=0.42, far=330, deep=c(0x16343C), shal=c(0x3E7C78), glint=0.08),
    'night': dict(az=30, el=24, zen=c(0x050A1C), mid=c(0x0E1C3C), hor=c(0x2C426A), sun=c(0x8FA6D8), amb=c(0x36486E),
                  fog=c(0x1E3052), lit=c(0x5A6E98), dark=c(0x0E1730), cover=0.0, far=480, deep=c(0x04101F), shal=c(0x17505A), glint=0.85),
}


def sky(name, p, seed):
    y, x = np.mgrid[0:H, 0:W]
    az = x / PPR
    el = (HOR - y) / PPR
    saz, sel = np.radians(p['az']), np.radians(p['el'])
    d = np.stack([np.sin(az) * np.cos(el), np.sin(el), np.cos(az) * np.cos(el)], -1)
    s = np.array([np.sin(saz) * np.cos(sel), np.sin(sel), np.cos(saz) * np.cos(sel)])
    mu = np.clip(d @ s, -1, 1)
    e = np.clip(el, 0, None)
    # wider bands than the texture shows: the zenith is above it
    t1, t2 = smooth(0, 0.26, e)[..., None], smooth(0.16, 1.05, e)[..., None]
    img = p['hor'] * (1 - t1) + p['mid'] * t1
    img = img * (1 - t2) + p['zen'] * t2
    warm = np.clip(mu, 0, 1)[..., None]
    img = img + (p['sun'] * 0.55 - img * 0.35) * (warm ** 9) * (0.55 if name != 'grey' else 0.25)
    img = img + p['sun'] * (warm ** 60) * (0.28 if name != 'grey' else 0.1)
    if name == 'night':
        rng = np.random.default_rng(3)
        for _ in range(900):
            sx, sy = rng.integers(0, W), rng.integers(0, HOR - 6)
            img[sy, sx] += rng.uniform(0.15, 0.8) ** 1.5 * smooth(0, 60, HOR - sy)
        disc, r = 1.0, 0.035
        ang = np.arccos(mu)
        m = smooth(r + 0.003, r - 0.001, ang)[..., None]
        moon = np.array([0.93, 0.94, 0.88]) * (0.86 + 0.25 * fbm(d[..., 0] * 40, d[..., 1] * 40, d[..., 2] * 40, 3, 5))[..., None]
        img = img * (1 - m) + moon * m
    elif name != 'grey':
        ang = np.arccos(mu)
        r = 0.045 if name == 'dusk' else 0.036
        img = img + np.array([1, 0.97, 0.86]) * smooth(r + 0.012, r - 0.004, ang)[..., None] * 1.4
        img = img + p['sun'] * np.exp(-(ang / 0.10) ** 2)[..., None] * 0.5
    # clouds: a plane overhead; the layer thins towards the horizon in depth
    te = np.tan(np.maximum(el, 0.012)) + 0.055
    px, pz = np.sin(az) / te, np.cos(az) / te
    warp = fbm(px * 0.35, pz * 0.35, 3.3, 3, seed + 90)
    def dens(qx, qz):
        base = fbm(qx * 0.62 + warp * 0.9, qz * 0.62 + warp * 0.9, 0.0, 6, seed, 0.56)
        puff = ridged(qx * 1.9, qz * 1.9, 1.7, 4, seed + 31) * 0.13
        return base + puff
    a = dens(px, pz)
    k = 0.16
    b = dens(px + np.sin(saz) * k, pz + np.cos(saz) * k)
    lo = 0.17 - p['cover']
    cov = smooth(lo, lo + 0.17, a)
    cov *= smooth(0.0, 0.035, el) * (1.0 if p['cover'] > 0.2 else 0.95)
    thick = smooth(lo, lo + 0.45, a)
    light = np.clip(0.62 + (a - b) * 3.4 - thick * 0.42, 0, 1)
    light = light + (np.clip(mu, 0, 1) ** 6) * (1 - thick) * 0.5
    cl = p['dark'] + (p['lit'] - p['dark']) * np.clip(light, 0, 1.15)[..., None]
    haze = smooth(0.30, 0.0, el)[..., None] * 0.62
    cl = cl * (1 - haze) + p['hor'] * haze
    # cirrus, high and thin
    ci = fbm(px * 0.35 + pz * 0.1, pz * 1.7, 9.0, 5, seed + 60)
    ci = smooth(0.05, 0.5, ci) * 0.30 * smooth(0.05, 0.3, el) * (0 if name in ('grey',) else 1)
    img = img * (1 - ci[..., None]) + (p['lit'] * 0.92) * ci[..., None]
    img = img * (1 - cov[..., None]) + cl * cov[..., None]
    # under the horizon: the haze the far water dissolves into
    fogt = smooth(0.045, -0.004, el)[..., None]
    img = img * (1 - fogt) + p['fog'] * fogt
    return np.clip(img, 0, 1)


def build(pak):
    from PIL import Image
    import os
    dbg = os.environ.get('MJ_DEBUG')
    for i, (name, p) in enumerate(SKIES.items()):
        img = sky(name, p, 100 + i * 7)
        if dbg:
            Image.fromarray((img * 255).astype(np.uint8)).save(os.path.join(dbg, 'sky_%s.png' % name))
        pak.add('sky_' + name, rgb565(img), w=W, h=H, a=HOR)
        # the light: what mj_world.c reads into mj_light_t
        f = [np.radians(p['az']), np.radians(p['el']), *p['sun'], *p['amb'], *p['fog'], p['far'], *p['deep'], *p['shal'], p['glint']]
        # the sky by elevation for the water's mirror: from the picture up to its top, on to the zenith after
        prof = []
        for k in range(32):
            e = k / 31 * np.pi / 2
            row = int(round(HOR - e * PPR))
            if row >= 0:
                prof += list(np.median(img[max(0, row - 1):row + 2].reshape(-1, 3), axis=0))
            else:
                top = np.median(img[0:3].reshape(-1, 3), axis=0)
                t = min(1, (e - HOR / PPR) / 0.6)
                prof += list(top * (1 - t) + p['zen'] * t)
        f += prof
        pak.add('light_' + name, struct.pack('<%df' % len(f), *f), extra=len(f))
