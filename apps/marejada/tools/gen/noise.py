"""Gradient noise in numpy, 2D and 3D, and its sums of octaves."""
import numpy as np


def _hash(ix, iy, iz, seed):
    h = (ix.astype(np.int64) * 374761393 + iy.astype(np.int64) * 668265263 +
         iz.astype(np.int64) * 2147483647 + seed * 1274126177) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return h ^ (h >> 16)


def _grad(h, x, y, z):
    h = h & 15
    u = np.where(h < 8, x, y)
    v = np.where(h < 4, y, np.where((h == 12) | (h == 14), x, z))
    return np.where(h & 1, -u, u) + np.where(h & 2, -v, v)


def perlin(x, y, z=0.0, seed=0):
    x, y, z = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float), np.asarray(z, float))
    ix, iy, iz = np.floor(x), np.floor(y), np.floor(z)
    fx, fy, fz = x - ix, y - iy, z - iz
    f = lambda t: t * t * t * (t * (t * 6 - 15) + 10)
    u, v, w = f(fx), f(fy), f(fz)
    n = {}
    for a in (0, 1):
        for b in (0, 1):
            for c in (0, 1):
                n[a, b, c] = _grad(_hash(ix + a, iy + b, iz + c, seed), fx - a, fy - b, fz - c)
    mix = lambda p, q, t: p + (q - p) * t
    a = mix(mix(n[0, 0, 0], n[1, 0, 0], u), mix(n[0, 1, 0], n[1, 1, 0], u), v)
    b = mix(mix(n[0, 0, 1], n[1, 0, 1], u), mix(n[0, 1, 1], n[1, 1, 1], u), v)
    return mix(a, b, w)


def fbm(x, y, z=0.0, octaves=5, seed=0, gain=0.5, lac=2.03):
    s, a, t = 0.0, 1.0, 0.0
    for i in range(octaves):
        s = s + a * perlin(np.asarray(x) * lac ** i, np.asarray(y) * lac ** i, np.asarray(z) * lac ** i, seed + i * 17)
        t += a
        a *= gain
    return s / t


def ridged(x, y, z=0.0, octaves=5, seed=0, gain=0.5, lac=2.03):
    s, a, t = 0.0, 1.0, 0.0
    for i in range(octaves):
        n = 1 - 2 * np.abs(perlin(np.asarray(x) * lac ** i, np.asarray(y) * lac ** i, np.asarray(z) * lac ** i, seed + i * 17))
        s = s + a * n
        t += a
        a *= gain
    return s / t


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0 - 0.47


def rgb565(img, dither=0.6):
    """0..1 floats to the panel's byte order, with an ordered dither"""
    h, w = img.shape[:2]
    d = np.tile(BAYER, (h // 4 + 1, w // 4 + 1))[:h, :w] * dither
    r = np.clip(np.round(img[..., 0] * 31 + d), 0, 31).astype(np.uint16)
    g = np.clip(np.round(img[..., 1] * 63 + d), 0, 63).astype(np.uint16)
    b = np.clip(np.round(img[..., 2] * 31 + d), 0, 31).astype(np.uint16)
    return ((r << 11) | (g << 5) | b).astype('>u2')
