"""
MAREJADA - the sea: an ocean spectrum turned into looping tables.

swell   64 x 64 cells of 1 m, 32 frames over 8 s: height, slope x, slope z
        and foam (where the horizontal displacement folds over itself), one
        byte each. The game samples it twice, at two scales, for the waves
        that lift the skis.
ripple  128 x 128 texels over 6 m, 16 frames over 2.5 s: the slopes only.
        The game turns them into one texture a frame for the way the camera
        looks, so the glints move as they do on water.
foam    128 x 128, a pattern of bubbles: what the density is compared with.
"""
import numpy as np

G = 9.81


def spectrum(n, size, wind, wdir, cut_lo, cut_hi, seed, spread=2.0):
    rng = np.random.default_rng(seed)
    k1 = np.fft.fftfreq(n, d=size / n) * 2 * np.pi
    kx, kz = np.meshgrid(k1, k1)
    k = np.hypot(kx, kz)
    k[0, 0] = 1e-6
    L = wind * wind / G
    cosw = (kx * np.cos(wdir) + kz * np.sin(wdir)) / k
    ph = np.exp(-1.0 / (k * L) ** 2) / k ** 4 * np.abs(cosw) ** spread
    ph *= np.where(cosw < 0, 0.12, 1.0)
    lam = 2 * np.pi / k
    ph *= (lam > cut_lo) * (lam < cut_hi)
    ph[0, 0] = 0
    ph[n // 2, :] = 0
    ph[:, n // 2] = 0
    h0 = (rng.normal(size=(n, n)) + 1j * rng.normal(size=(n, n))) * np.sqrt(ph / 2)
    return kx, kz, k, h0


def loop(n, size, frames, period, wind, wdir, lo, hi, seed, chop, tension=0.0):
    """periodic in time: every frequency rounded to a multiple of 1/period"""
    kx, kz, k, h0 = spectrum(n, size, wind, wdir, lo, hi, seed)
    w = np.sqrt(G * k + tension * k ** 3)
    w0 = 2 * np.pi / period
    w = np.maximum(1, np.round(w / w0)) * w0
    neg = np.conj(np.roll(np.roll(h0[::-1, ::-1], 1, 0), 1, 1))
    out = []
    for f in range(frames):
        t = f * period / frames
        e = np.exp(-1j * w * t)
        ht = h0 * e + neg * np.conj(e)
        inv = lambda a: np.real(np.fft.ifft2(a)) * n * n
        h = inv(ht)
        sx, sz = inv(1j * kx * ht), inv(1j * kz * ht)
        jxx = inv(kx * kx / k * ht)
        jzz = inv(kz * kz / k * ht)
        jxz = inv(kx * kz / k * ht)
        out.append((h, sx, sz, jxx, jzz, jxz))
    a = np.array(out)
    s = 1.0 / a[:, 0].std()
    a *= s
    J = (1 - chop * a[:, 3]) * (1 - chop * a[:, 4]) - (chop * a[:, 5]) ** 2
    return a[:, 0], a[:, 1], a[:, 2], J


def bubbles(n=128, seed=5):
    """cells of foam: the distance to scattered points, wrapped, two sizes"""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:n, 0:n]
    out = np.zeros((n, n))
    for cnt, amp in ((70, 1.0), (420, 0.55)):
        p = rng.uniform(0, n, (cnt, 2))
        d1 = np.full((n, n), 1e9)
        d2 = np.full((n, n), 1e9)
        for px, py in p:
            dx = np.abs(x - px); dx = np.minimum(dx, n - dx)
            dy = np.abs(y - py); dy = np.minimum(dy, n - dy)
            d = np.hypot(dx, dy)
            m = d < d1
            d2 = np.where(m, d1, np.minimum(d2, d))
            d1 = np.where(m, d, d1)
        e = d2 - d1
        out += amp * np.exp(-e / (n / np.sqrt(cnt) * 0.22))
    f = np.fft.fft2(rng.normal(size=(n, n)))
    k = np.hypot(*np.meshgrid(np.fft.fftfreq(n) * n, np.fft.fftfreq(n) * n)) + 1
    noise = np.real(np.fft.ifft2(f / k ** 1.3))
    out += noise / noise.std() * 0.22
    r = np.argsort(np.argsort(out.ravel())).reshape(n, n) / (n * n - 1)
    return (r * 255).astype(np.uint8)


def i8(a):
    return np.clip(np.round(a), -127, 127).astype(np.int8)


def build(pak):
    # metres of height for sigma = 1; the game scales it by the sea's state
    h, sx, sz, J = loop(64, 64.0, 32, 8.0, 9.0, 0.5, 3.0, 60.0, 11, 1.15)
    foam = np.clip((0.35 - J) / 0.9, 0, 1) ** 0.8 * 255
    a = np.stack([i8(h * 36), i8(sx * 127), i8(sz * 127), foam.astype(np.uint8).view(np.int8)], -1)
    pak.add('swell', a, w=64, h=64, extra=32)
    h, sx, sz, _ = loop(128, 6.0, 16, 2.5, 3.2, 0.9, 0.14, 3.0, 21, 0.0, tension=7e-5)
    s = 42 / np.hypot(sx.std(), sz.std())
    pak.add('ripple', np.stack([i8(sx * s), i8(sz * s)], -1), w=128, h=128, extra=16)
    pak.add('bubbles', bubbles(), w=128, h=128)
