#!/usr/bin/env python3
"""Compresses the embedded language catalogues at build time.

    pack_lang.py components/aos_ui/aos_lang_embedded.c out.c

aos_lang_embedded.c (tools/gen_lang.py embed) stays in the repository as
text, so that a translation can be read and reviewed in a diff. What the
firmware and the simulator compile is this script's output: the same tables
with every catalogue as a zlib stream, which embedded_dup() (aos_i18n.c)
opens one at a time. 243 KB of flash become about 118.

A catalogue that does not get smaller goes in as it is.
"""
import ast
import re
import sys
import zlib


def main():
    src, dst = sys.argv[1], sys.argv[2]
    text = open(src, encoding="utf-8").read()
    raw = packed = count = 0

    def blob(m):
        nonlocal raw, packed, count
        name = m.group(1)
        data = b"".join(ast.literal_eval('"%s"' % s).encode("utf-8")
                        for s in re.findall(r'^    "((?:[^"\\]|\\.)*)"$', m.group(2), re.M))
        if len(re.findall(r"^    \"", m.group(2), re.M)) != data.count(b"\n"):
            sys.exit("pack_lang: %s: a line was not understood" % name)
        z = zlib.compress(data, 9)
        if len(z) >= len(data):
            z = data
        raw += len(data)
        packed += len(z)
        count += 1
        sizes[name] = (len(data), len(z))
        rows = [", ".join("%d" % b for b in z[i:i + 24]) for i in range(0, len(z), 24)]
        return "static const unsigned char %s[] = {\n%s\n};\n" % (name, ",\n".join(rows))

    sizes = {}
    text = re.sub(r"^static const char (blob_\w+)\[\] =\n(.*?)^    ;\n", blob, text,
                  flags=re.M | re.S)
    text, rows = re.subn(r'^    \{ ("[^"]+\.lang"), (blob_\w+) \},$',
                         lambda m: "    { %s, %s, %d, %d }," % ((m.group(1), m.group(2)) + sizes[m.group(2)]),
                         text, flags=re.M)
    if not count or rows != count or "static const char blob_" in text:
        sys.exit("pack_lang: %s does not look like gen_lang.py's output" % src)
    with open(dst, "w", encoding="utf-8") as f:
        f.write(text)
    print("pack_lang: %d catalogues, %d KB -> %d KB" % (count, raw // 1024, packed // 1024))


if __name__ == "__main__":
    main()
