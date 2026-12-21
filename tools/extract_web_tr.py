#!/usr/bin/env python3
"""Pull the portal's translation dictionaries out of the HTML pages.

Every portal page carries its own dictionaries for the languages the
firmware embeds: `const TR = { en: {...}, de: {...} };` handed to
`aos.init(TR)`, with short keys ("btn_guardar"); the Spanish is the HTML
itself. `aos.js` has one more, `NAV`, with the menu and the status strip
that every page shares.

Languages that live only on the card (fr, it, pt...) are not written into
the HTML: the portal loads them from `/lang/<code>/web/<page>.json`, one flat
`{key: text}` object per page, plus `_portal.json` for `NAV`. This script is
the bridge between the two:

    python3 tools/extract_web_tr.py dump > tr.json
        every page's embedded dictionaries, as
        {"<page>": {"src": path, "en": {...}, "de": {...}}, "_portal": ...}

    python3 tools/extract_web_tr.py check fr
        for each page, the keys of its `en` dictionary that
        lang/fr/web/<page>.json lacks, has empty, or has but `en` lost

    python3 tools/extract_web_tr.py template fr
        write lang/fr/web/<page>.json for the pages that have none yet, and
        add any missing key to those that do, with the English text as a
        placeholder, keeping every translation already there

    python3 tools/extract_web_tr.py fill fr fr-pages.tsv ...
        write lang/fr/web/<page>.json from translations kept as TSV,
        `page<TAB>key<TAB>text` (`\\n`, `\\t` and `\\\\` escaped); every key
        of every page's `en` must be there, or nothing is written

`<page>` is the HTML file name without `.html` (wifi, ajustes, clima,
face_navidad). Pages are found in components/aos_web/, apps/*/web/ and
faces/*/web/.

The dictionaries are JavaScript, not JSON (unquoted keys, strings joined
with `+`), so they are evaluated by Node in an empty context: `node` must be
on the PATH. Nothing in them runs but the object literal itself.
"""

import argparse
import glob
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main_checkout():
    """sim/sim_fs is not in git, so a worktree reads the main checkout's."""
    try:
        common = subprocess.check_output(
            ["git", "rev-parse", "--path-format=absolute",
             "--git-common-dir"], cwd=ROOT, text=True).strip()
        return os.path.dirname(common)
    except (OSError, subprocess.CalledProcessError):
        return ROOT


DEFAULT_LANG = os.path.join(main_checkout(), "sim", "sim_fs", "lang")

PAGE_GLOBS = ["components/aos_web/*.html", "apps/*/web/*.html",
              "faces/*/web/*.html"]
AOS_JS = "components/aos_web/aos.js"

EVAL_JS = r"""
const vm = require("vm");
let src = "";
process.stdin.on("data", d => src += d);
process.stdin.on("end", () => {
  const out = {};
  for (const [name, text] of Object.entries(JSON.parse(src))) {
    try {
      out[name] = vm.runInNewContext("(" + text + ")", {}, {timeout: 1000});
    } catch (e) {
      out[name] = {"__error__": String(e)};
    }
  }
  process.stdout.write(JSON.stringify(out));
});
"""


def object_after(text, marker):
    """The `{...}` literal that follows `marker`, matched brace by brace,
    skipping strings and comments. None if the marker is not there."""
    at = text.find(marker)
    if at < 0:
        return None
    i = text.index("{", at + len(marker) - 1)
    start, depth, n = i, 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'`":
            q = c
            i += 1
            while i < n and text[i] != q:
                i += 2 if text[i] == "\\" else 1
        elif text.startswith("//", i):
            i = text.find("\n", i)
            if i < 0:
                break
        elif text.startswith("/*", i):
            i = text.find("*/", i) + 1
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
        i += 1
    raise ValueError("unbalanced braces after %r" % marker)


def pages():
    """{page name: path}; a name used twice is an error, since the JSON
    files are named after it."""
    out = {}
    for pattern in PAGE_GLOBS:
        for path in sorted(glob.glob(os.path.join(ROOT, pattern))):
            name = os.path.splitext(os.path.basename(path))[0]
            if name in out:
                sys.exit("two pages named %s: %s and %s"
                         % (name, out[name], path))
            out[name] = path
    return out


def dump():
    literals, srcs = {}, {}
    for name, path in pages().items():
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        lit = object_after(text, "const TR = {")
        if lit is None:
            lit = object_after(text, "var TR = {")
        if lit is not None:
            literals[name] = lit
            srcs[name] = os.path.relpath(path, ROOT)
    with open(os.path.join(ROOT, AOS_JS), encoding="utf-8") as fh:
        literals["_portal"] = object_after(fh.read(), "var NAV = {")
        srcs["_portal"] = AOS_JS

    res = subprocess.run(["node", "-e", EVAL_JS], input=json.dumps(literals),
                         capture_output=True, text=True, check=True)
    evaluated = json.loads(res.stdout)
    out = {}
    for name, d in evaluated.items():
        if "__error__" in d:
            sys.exit("%s: %s" % (srcs[name], d["__error__"]))
        entry = {"src": srcs[name]}
        for code, dic in d.items():
            if code == "es" and name == "_portal":
                entry["es"] = dic
            elif isinstance(dic, dict):
                entry[code] = {k: v for k, v in dic.items()
                               if isinstance(v, str)}
        out[name] = entry
    return out


def json_path(lang_dir, code, page):
    return os.path.join(lang_dir, code, "web", page + ".json")


def read_json(path):
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)


def write_json(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        json.dump(data, fh, ensure_ascii=False, indent=1)
        fh.write("\n")


def cmd_dump(args):
    json.dump(dump(), sys.stdout, ensure_ascii=False, indent=1)
    print()


def cmd_check(args):
    bad = 0
    for page, entry in sorted(dump().items()):
        en = entry.get("en", {})
        have = read_json(json_path(args.lang, args.code, page))
        if have is None:
            print("%s: no %s/web/%s.json (%d keys)"
                  % (page, args.code, page, len(en)))
            bad += 1
            continue
        missing = [k for k in en if k not in have]
        empty = [k for k in en if k in have and not have[k].strip()]
        extra = [k for k in have if k not in en]
        if missing or empty or extra:
            bad += 1
            print("%s: missing %s, empty %s, gone from en %s"
                  % (page, missing[:6], empty[:6], extra[:6]))
    print("%s: %s" % (args.code, "complete" if not bad
                      else "%d pages to fix" % bad))
    return 1 if bad else 0


def cmd_template(args):
    for page, entry in sorted(dump().items()):
        en = entry.get("en", {})
        path = json_path(args.lang, args.code, page)
        have = read_json(path) or {}
        data = {k: have.get(k, v) for k, v in en.items()}
        write_json(path, data)
    print("wrote %s/web/*.json" % args.code)


def unescape(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s) and s[i + 1] in "nt\\":
            out.append({"n": "\n", "t": "\t", "\\": "\\"}[s[i + 1]])
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def cmd_fill(args):
    got = {}
    for path in args.tsv:
        with open(path, encoding="utf-8") as fh:
            for n, raw in enumerate(fh, 1):
                line = raw.rstrip("\n")
                if not line or line.startswith("#"):
                    continue
                parts = line.split("\t")
                if len(parts) != 3:
                    sys.exit("%s:%d: want page<TAB>key<TAB>text" % (path, n))
                got[(parts[0], parts[1])] = unescape(parts[2])
    pages_tr = dump()
    missing = [(p, k) for p, e in pages_tr.items() for k in e.get("en", {})
               if not got.get((p, k), "").strip()]
    if missing:
        for p, k in missing[:20]:
            print("missing: %s %s" % (p, k))
        sys.exit("%d keys missing or empty; nothing written" % len(missing))
    for page, entry in sorted(pages_tr.items()):
        data = {k: got[(page, k)] for k in entry.get("en", {})}
        write_json(json_path(args.lang, args.code, page), data)
    extra = [pk for pk in got if pk[0] not in pages_tr
             or pk[1] not in pages_tr[pk[0]].get("en", {})]
    print("wrote %d pages to %s/web/%s" % (
        len(pages_tr), args.code,
        "" if not extra else " (%d rows no page uses)" % len(extra)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--lang", default=DEFAULT_LANG,
                    help="lang/ directory (default sim/sim_fs/lang)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("dump")
    for name in ("check", "template", "fill"):
        p = sub.add_parser(name)
        p.add_argument("code")
        if name == "fill":
            p.add_argument("tsv", nargs="+")
    args = ap.parse_args()
    return {"dump": cmd_dump, "check": cmd_check, "template": cmd_template,
            "fill": cmd_fill}[args.cmd](args) or 0


if __name__ == "__main__":
    sys.exit(main())
