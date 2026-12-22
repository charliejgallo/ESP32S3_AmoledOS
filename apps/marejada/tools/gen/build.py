#!/usr/bin/env python3
"""
MAREJADA - builds assets/marejada.pak from code: nothing is drawn by hand.

    python3 tools/gen/build.py            everything
    MJ_DEBUG=/tmp/x python3 ...           and leaves the pictures there
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import models         # noqa: E402
import pak            # noqa: E402
import sea            # noqa: E402
import sky            # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

if __name__ == '__main__':
    p = pak.Pak()
    sea.build(p)
    sky.build(p)
    models.build(p)
    try:
        import world
        world.build(p)
    except ImportError:
        pass
    p.write(os.path.join(ROOT, 'assets', 'marejada.pak'))
