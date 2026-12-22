#!/usr/bin/env python3
"""Build the watch's fr/it/pt catalogs from P4OS and hand-made translations.

P4OS (the sister project) ships French, Italian and Portuguese packs in the
same format as ours, with the same key: the Spanish string. So most of a
new language is a lookup. This walks every catalog of the English pack,
which is the complete list of keys, and writes the same file for each
target language with the value taken, in this order, from:

  1. --extra TSV files (`key<TAB>value`): translations made by hand for the
     keys P4OS does not have, or to replace one of its values here;
  2. the catalog already in the target directory, so running this again
     never undoes work (unless --fresh);
  3. the P4OS catalog with the same file name;
  4. P4OS `_sistema.lang`, then `_portal.lang`;
  5. any other P4OS catalog (the most common value if they disagree).

Keys found nowhere keep the Spanish (what the
watch would show anyway) and go to the --todo file, as `file<TAB>key<TAB>
en<TAB>de<TAB>hint`, ready to be translated and fed back with --extra. So do
the P4OS values whose English differs from ours: the same Spanish may mean
something else there; the hint column carries the P4OS value.

An --extra row may also be `file<TAB>key<TAB>value`, for one catalog only.

    python3 tools/import_p4os_lang.py fr it pt
    python3 tools/import_p4os_lang.py --extra fr.tsv --todo todo-fr.tsv fr

The output mirrors the English file line by line (comments and `#:`
references included), so a diff against `en/` shows only the values.

French: P4OS writes "oe" where French wants the ligature, because its fonts
lacked it. AmoledOS fonts have it, so the usual words are turned into "œ",
except in the apps that draw with their own ASCII-only font.
"""

import argparse
import collections
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_lang import read_pack  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main_checkout():
    """The main checkout: P4OS is the folder beside it, not beside a worktree."""
    try:
        common = subprocess.check_output(
            ["git", "rev-parse", "--path-format=absolute",
             "--git-common-dir"], cwd=ROOT, text=True).strip()
        return os.path.dirname(common)
    except (OSError, subprocess.CalledProcessError):
        return ROOT


MAIN = main_checkout()
DEFAULT_LANG = os.path.join(ROOT, "sim", "sim_fs", "lang")
DEFAULT_P4OS = os.path.join(os.path.dirname(MAIN), "P4OS", "lang")

META = {
    "fr": "Français",
    "it": "Italiano",
    "pt": "Português (Brasil)",
}

# Catalogs whose app draws text with its own ASCII-only font: no accents,
# no ligature. P4OS already writes them that way.
ASCII_ONLY = {"demo.2043.lang", "demo.arkanos.lang", "demo.claudito.lang",
              "demo.chatarra.lang"}

# "oe" -> "œ" in French: these words and their plurals, any case.
OE_WORDS = re.compile(
    r"\b(n|c|s|ch|v|b|man|m|ranc)?(oe)(?=(ud|ur|il|uvre|u|uf)s?x?\b)",
    re.IGNORECASE)

SPEC = re.compile(r"%[-+0#]*\d*(?:\.\d+)?(?:l|ll|h|z)?[diouxXeEfgGcsp%]")


def shown(key):
    return key.split("\\x04", 1)[1] if "\\x04" in key else key


def ligature(text):
    def swap(m):
        lig = "Œ" if m.group(2)[0] == "O" else "œ"
        return (m.group(1) or "") + lig
    return OE_WORDS.sub(swap, text)


def load_dir(path):
    packs = {}
    if not os.path.isdir(path):
        return packs
    for name in sorted(os.listdir(path)):
        if name.endswith(".lang"):
            packs[name] = read_pack(os.path.join(path, name))
    return packs


def read_extra(paths):
    out = {}
    for p in paths:
        with open(p, encoding="utf-8") as fh:
            for raw in fh:
                line = raw.rstrip("\n").rstrip("\r")
                if not line or line.startswith("#") or "\t" not in line:
                    continue
                parts = line.split("\t")
                if len(parts) == 3 and parts[0].endswith(".lang"):
                    out[(parts[0], parts[1])] = parts[2]
                else:
                    key, val = line.split("\t", 1)
                    out[key] = val
    return out


class P4OS:
    def __init__(self, root, code):
        self.tr = load_dir(os.path.join(root, code))
        self.en = load_dir(os.path.join(root, "en"))
        if not self.tr:
            sys.exit("no P4OS pack at %s" % os.path.join(root, code))
        self.anywhere = collections.defaultdict(collections.Counter)
        for name, pack in self.tr.items():
            for key, val in pack.items():
                if self.usable(name, key, val):
                    self.anywhere[key][val] += 1

    @staticmethod
    def usable(name, key, val):
        # P4OS packs are complete, so a value equal to the Spanish is a real
        # translation ("Cancelar" in Portuguese), not a forgotten one.
        return bool(val)

    def lookup(self, name, key):
        """(value, P4OS English of that value) or (None, None)."""
        for src in (name, "_sistema.lang", "_portal.lang"):
            val = self.tr.get(src, {}).get(key)
            if val is not None and self.usable(src, key, val):
                return val, self.en.get(src, {}).get(key)
        votes = self.anywhere.get(key)
        if votes:
            val = votes.most_common(1)[0][0]
            for src, pack in self.tr.items():
                if pack.get(key) == val:
                    return val, self.en.get(src, {}).get(key)
        return None, None


def check_value(name, key, val, warn):
    a = sorted(SPEC.findall(shown(key)))
    b = sorted(SPEC.findall(val))
    if a != b:
        warn.append("%s: format %s vs %s in %r" % (name, a, b, key[:50]))
    if "\t" in val:
        warn.append("%s: TAB in the value of %r" % (name, key[:50]))


def build(code, args, extra):
    p4 = P4OS(args.p4os, code)
    en_dir = os.path.join(args.lang, "en")
    de = load_dir(os.path.join(args.lang, "de"))
    out_dir = os.path.join(args.lang, code)
    os.makedirs(out_dir, exist_ok=True)
    existing = {} if args.fresh else load_dir(out_dir)

    counts = collections.Counter()
    todo, warn = [], []
    for name in sorted(os.listdir(en_dir)):
        if not name.endswith(".lang"):
            continue
        with open(os.path.join(en_dir, name), encoding="utf-8") as fh:
            src = fh.read().split("\n")
        lines = []
        for line in src:
            if line.startswith("# amoledos-lang"):
                line = re.sub(r"es -> \w+", "es -> " + code, line)
            if not line or line.startswith("#") or "\t" not in line:
                lines.append(line)
                continue
            key, en_val = line.split("\t", 1)
            hand = extra.get((name, key), extra.get(key))
            kept = existing.get(name, {}).get(key)
            if hand is not None:
                val = hand
                counts["hand"] += 1
            elif kept:
                val = kept
                counts["kept"] += 1
                if kept == shown(key) and en_val != shown(key):
                    # Maybe a real word that looks the same ("Vertical"),
                    # maybe a key the last run could not translate: keep
                    # it, but list it.
                    todo.append((name, key, en_val,
                                 de.get(name, {}).get(key, ""), kept))
            else:
                val, p4_en = p4.lookup(name, key)
                if val is not None and p4_en not in (None, en_val):
                    # Same Spanish, different English: P4OS may mean
                    # something else ("Acuario": Aquarius there, an
                    # aquarium here). Keep its value for now, but review it.
                    counts["review"] += 1
                    todo.append((name, key, en_val,
                                 de.get(name, {}).get(key, ""), val))
                elif val is not None:
                    counts["p4os"] += 1
                elif en_val == shown(key):
                    val = en_val          # a name or symbol English keeps
                    counts["same"] += 1
                else:
                    val = shown(key)
                    counts["todo"] += 1
                    todo.append((name, key, en_val,
                                 de.get(name, {}).get(key, ""), ""))
            if code == "fr" and name not in ASCII_ONLY:
                val = ligature(val)
            check_value(name, key, val, warn)
            lines.append("%s\t%s" % (key, val))
        with open(os.path.join(out_dir, name), "w", encoding="utf-8") as fh:
            fh.write("\n".join(lines))

    with open(os.path.join(out_dir, "meta.txt"), "w", encoding="utf-8") as fh:
        fh.write("name=%s\nformat=1\n" % META.get(code, code))

    if args.todo:
        path = args.todo.replace("{code}", code)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write("# file\tkey\ten\tde\tvalue to review\n")
            for row in todo:
                fh.write("\t".join(row) + "\n")
    print("%s: %d already there, %d from P4OS, %d by hand, %d kept as in "
          "English, %d from P4OS to review, %d left in Spanish"
          % (code, counts["kept"], counts["p4os"], counts["hand"],
             counts["same"], counts["review"], counts["todo"]))
    for w in warn[:args.max_warnings]:
        print("  warning: " + w)
    if len(warn) > args.max_warnings:
        print("  ... %d more warnings" % (len(warn) - args.max_warnings))
    return counts["todo"]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("codes", nargs="+", help="fr, it, pt...")
    ap.add_argument("--lang", default=DEFAULT_LANG,
                    help="our lang/ directory (default sim/sim_fs/lang)")
    ap.add_argument("--p4os", default=DEFAULT_P4OS,
                    help="P4OS lang/ directory (default ../P4OS/lang)")
    ap.add_argument("--extra", action="append", default=[],
                    help="TSV of hand translations; {code} is replaced by "
                         "the language code. Repeatable.")
    ap.add_argument("--todo", help="where to list the keys still missing; "
                                   "{code} is replaced by the language code")
    ap.add_argument("--fresh", action="store_true",
                    help="ignore the catalogs already in the target "
                         "directory and rebuild from P4OS and --extra")
    ap.add_argument("--max-warnings", type=int, default=20)
    args = ap.parse_args()

    missing = 0
    for code in args.codes:
        paths = [p.replace("{code}", code) for p in args.extra]
        extra = read_extra([p for p in paths if os.path.exists(p)])
        missing += build(code, args, extra)
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
