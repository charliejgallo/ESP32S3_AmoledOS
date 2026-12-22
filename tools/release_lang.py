#!/usr/bin/env python3
"""The languages folder of a release: what lang.zip and gen_store.py take.

    python3 tools/release_lang.py --old <the last release's lang.zip, unzipped> --out <folder>

It is sim/sim_fs/lang without the pseudo language, except that a catalogue
whose strings did not change goes byte for byte as the last release had it.
The Store tells a new version by its hash, so a changed comment (`#: file`)
would offer an update of every app for nothing.
"""

import argparse
import os
import shutil

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CODES = ("en", "de", "fr", "it", "pt")
SKIP = {"face.hello.lang", ".DS_Store"}         # the example face is not released


def strings(path):
    """The pairs of a catalogue: their order says nothing to the watch."""
    with open(path, encoding="utf-8") as f:
        return sorted(l.rstrip("\r\n") for l in f if l.strip() and not l.startswith("#"))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--old", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    if os.path.exists(a.out):
        raise SystemExit("%s is there already" % a.out)
    src = os.path.join(REPO, "sim", "sim_fs", "lang")
    for code in CODES:
        kept, changed, new = 0, [], []
        for folder, _, files in os.walk(os.path.join(src, code)):
            for n in sorted(set(files) - SKIP):
                p = os.path.join(folder, n)
                rel = os.path.relpath(p, src)
                old = os.path.join(a.old, rel)
                if not os.path.exists(old):
                    new.append(n)
                elif n.endswith(".lang") and strings(p) == strings(old):
                    p = old
                    kept += 1
                elif open(p, "rb").read() != open(old, "rb").read():
                    changed.append(n)
                dst = os.path.join(a.out, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copyfile(p, dst)
        print("%s: %d as they were, changed: %s; new: %s" % (
            code, kept, ", ".join(changed) or "none", ", ".join(new) if len(new) < 12 else len(new)))


if __name__ == "__main__":
    main()
