#!/usr/bin/env python3
"""
Feeds tz_check (mundo_tz.h against the C library) every city of the face's
page: its POSIX string and its IANA name.

    cc -O2 -o /tmp/tz_check faces/face_mundo/test/tz_check.c
    python3 faces/face_mundo/test/tz_check.py /tmp/tz_check
"""
import os
import re
import subprocess
import sys

PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "web", "face_mundo.html")


def main():
    src = open(os.environ.get("MUNDO_PAGE", PAGE), encoding="utf-8").read()
    block = re.search(r"const CIUDADES = \[(.*?)\n\];", src, re.S).group(1)
    pairs = sorted(set(re.findall(r'(?:"[^"]*"|\[[^\]]*\]), [-\d.]+, [-\d.]+, "([^"]+)", "([^"]+)"\]', block)))
    inp = "".join("%s %s\n" % p for p in pairs)
    r = subprocess.run([sys.argv[1]], input=inp, text=True)
    sys.exit(r.returncode)


if __name__ == "__main__":
    main()
