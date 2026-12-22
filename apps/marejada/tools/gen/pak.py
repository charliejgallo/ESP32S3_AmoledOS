"""
MAREJADA - the pack's writer.

    MJPK, u16 version, u16 entries, then 48 bytes an entry:
      name[24], u8 type, u8 flags, u16 w, u16 h, i16 a, i16 b, u16 extra,
      u32 offset, u32 compressed size, u32 raw size
    then the data, one LZ4 block an entry. In parts of 7 MB (x.pak, x.pak.1):
    the portal and the Store take 8 MB a file; the game reads them as one.

The compressor is lz4c.c beside this file, built on demand: in Python it
takes minutes for a map.
"""
import ctypes
import os
import struct
import subprocess
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
PART = 7 * 1024 * 1024
VERSION = 1
_lib = None


def _load():
    global _lib
    if _lib is None:
        so = os.path.join(tempfile.gettempdir(), 'mj_lz4c_%d.so' % os.getuid())
        src = os.path.join(HERE, 'lz4c.c')
        if not os.path.exists(so) or os.path.getmtime(so) < os.path.getmtime(src):
            tmp = so + '.%d' % os.getpid()
            subprocess.check_call(['cc', '-O2', '-shared', '-fPIC', '-o', tmp, src])
            os.replace(tmp, so)
        _lib = ctypes.CDLL(so)
        _lib.mj_lz4.restype = ctypes.c_long
    return _lib


def lz4(raw):
    cap = len(raw) + len(raw) // 200 + 64
    out = ctypes.create_string_buffer(cap)
    n = _load().mj_lz4(raw, ctypes.c_long(len(raw)), out, ctypes.c_long(cap))
    assert n > 0
    return out.raw[:n]


class Pak:
    def __init__(self):
        self.e = []

    def add(self, name, data, typ=0, w=0, h=0, a=0, b=0, extra=0, flags=0):
        assert len(name) < 24, name
        assert all(x['name'] != name for x in self.e), name
        raw = data.tobytes() if isinstance(data, np.ndarray) else bytes(data)
        self.e.append(dict(name=name, typ=typ, w=w, h=h, a=a, b=b, extra=extra,
                           flags=flags, c=lz4(raw), raw=len(raw)))

    def write(self, path):
        off = 8 + 48 * len(self.e)
        tab = b''
        for x in self.e:
            tab += struct.pack('<24sBBHHhhHIII', x['name'].encode(), x['typ'], x['flags'],
                               x['w'], x['h'], x['a'], x['b'], x['extra'], off, len(x['c']), x['raw'])
            off += len(x['c'])
        blob = b'MJPK' + struct.pack('<HH', VERSION, len(self.e)) + tab + b''.join(x['c'] for x in self.e)
        i = 0
        while i * PART < len(blob):
            with open(path + ('.%d' % i if i else ''), 'wb') as f:
                f.write(blob[i * PART:(i + 1) * PART])
            i += 1
        while os.path.exists(path + '.%d' % i):
            os.remove(path + '.%d' % i)
            i += 1
        raw = sum(x['raw'] for x in self.e)
        print('%s: %d entries, %.2f MB (%.2f MB raw)' % (path, len(self.e), len(blob) / 1e6, raw / 1e6))
