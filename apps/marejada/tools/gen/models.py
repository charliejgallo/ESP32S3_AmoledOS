"""Packs assets/models/*.npz (tools/blender writes them) as meshes:
nv x (i16 x, y, z, i8 nx, ny, nz, u8 ao, tag, 0), nt x (u16 a, b, c, u8
material, 0), then the poses' offsets, i8 in 1/128 m."""
import glob
import os
import struct

import numpy as np

from mats import MATS

HERE = os.path.dirname(os.path.abspath(__file__))
DIR = os.path.join(HERE, '..', '..', 'assets', 'models')


def blob(d):
    v, n, t, m, ao, g = d['v'], d['n'], d['t'], d['m'], d['ao'], d['g']
    size = np.abs(v).max()
    unit = int(min(4096, 32000 // max(size, 0.01)))
    vb = np.zeros(len(v), dtype=[('p', '<i2', 3), ('n', 'i1', 3), ('ao', 'u1'), ('g', 'u1'), ('z', 'u1')])
    vb['p'] = np.round(v * unit)
    vb['n'] = np.round(n * 127)
    vb['ao'] = np.clip(ao * 255, 0, 255)
    vb['g'] = g
    tb = np.zeros(len(t), dtype=[('i', '<u2', 3), ('m', 'u1'), ('z', 'u1')])
    # by material: the watch changes state less
    o = np.argsort(m, kind='stable')
    # the axes are left-handed: outwards here is clockwise on the screen
    tb['i'], tb['m'] = t[o][:, [0, 2, 1]], m[o]
    raw = vb.tobytes() + tb.tobytes()
    np_ = 0
    if 'poses' in d:
        np_ = len(d['poses'])
        for p in d['poses'][1:]:
            raw += np.clip(np.round((p - d['poses'][0]) * 128), -127, 127).astype(np.int8).tobytes()
    return raw, unit, np_, float(np.linalg.norm(v, axis=1).max())


def build(pak):
    raw = b''.join(struct.pack('4B', (c >> 16) & 255, (c >> 8) & 255, c & 255, int(s * 255)) for _, c, s in MATS)
    pak.add('mats', raw, w=len(MATS))
    for f in sorted(glob.glob(os.path.join(DIR, '*.npz'))):
        d = dict(np.load(f))
        raw, unit, poses, r = blob(d)
        pak.add('m_' + os.path.basename(f)[:-4], raw, w=len(d['v']), h=len(d['t']), a=poses, b=unit, extra=int(np.ceil(r * 16)))
