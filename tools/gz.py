#!/usr/bin/env python3
"""gz.py in out.gz: gzip with no name and no date, so that the same page gives
the same bytes (components/aos_web/CMakeLists.txt). The header is then always
10 bytes, which aos_web.c's pagina() relies on."""
import gzip
import sys

with open(sys.argv[1], "rb") as f:
    data = f.read()
with open(sys.argv[2], "wb") as f:
    f.write(gzip.compress(data, 9, mtime=0))
