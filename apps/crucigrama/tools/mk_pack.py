#!/usr/bin/env python3
"""
CRUCIGRAMA - builds crucigrama.pak, the 5x5 mini crosswords of the app.

    python3 apps/crucigrama/tools/mk_pack.py build [--count 366] [--seed 1]
            [--out apps/crucigrama/assets/crucigrama.pak]
    python3 apps/crucigrama/tools/mk_pack.py show <pack> <lang> <first> [n]
    python3 apps/crucigrama/tools/mk_pack.py stats

Where the puzzles come from: tools/lex/<lang>_5.tsv and <lang>_34.tsv, a
lexicon written for this project (word TAB clue, see tools/lex/BRIEF.md).
Every answer of every grid is a word of that lexicon and is clued with its
line; tools/lex/<lang>_drop.txt lists words taken out after review. Nothing
is downloaded.

The filler: a grid is one of the twelve 5x5 shapes that are symmetric under
a half turn, have every white square in an across AND a down word, no word
shorter than three letters and all the white squares connected (masks()
finds them). It is filled by backtracking, the most constrained word first,
the candidates at random with the less used a little ahead. A puzzle is kept when none of its words was used in the last
RECENT puzzles of the same language (10, 30 or 90 by length) and no word
has been used MAXUSE times (12, 5, 3); when the end of the year gets stuck
(300 grids in a row that do not fill), those caps ease a quarter and the
log says so,
so that the daily puzzles, which go through the pack in order, do not
repeat themselves.

The pack (little endian):

    0   "CRPK"
    4   u8 version (1), u8 languages, u16 record size (48)
    8   per language, 24 bytes:
          char code[2], u16 puzzles, u32 edition (CRC-32 of its records:
          the app forgets saved progress of another edition),
          u32 first puzzle record, u32 clues, u32 clue index, u32 clue text
    record, 48 bytes:
          u8 grid[25]   0 a black square, else the letter: 'A'..'Z', 0xD1 = Ñ
          u8 words      how many words the grid has (at most 10)
          u16 clue[10]  the clue of each word, the across words first, each
                        group in reading order of its first square
          u8 pad[2]
    clue index: u32 per clue + 1, offsets into the clue text
    clue text:  UTF-8, one after the other, no terminator
"""
import os
import random
import re
import struct
import sys
import time
import unicodedata
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
LEX = os.path.join(HERE, 'lex')
LANGS = ['es', 'en', 'de']
REC = 48
MAXW = 10
# A word does not come back within RECENT[len] puzzles, nor more than
# MAXUSE[len] times in the whole set. The short words are few (Spanish and
# German have about 200 common ones of three letters that clue cleanly), so
# they come back sooner.
RECENT = {3: 10, 4: 30, 5: 90}
MAXUSE = {3: 12, 4: 5, 5: 3}
CLUE_MAX = 45


# ---------------------------------------------------------------- shapes

def runs(line):
    out, c = [], 0
    for x in line + [1]:
        if x == 0:
            c += 1
        else:
            if c:
                out.append(c)
            c = 0
    return out


def masks():
    res = []
    for bits in range(1 << 13):
        m = [0] * 25
        for k in range(13):
            if bits >> k & 1:
                m[k] = m[24 - k] = 1
        if sum(m) > 8:
            continue
        rows = [m[r * 5:r * 5 + 5] for r in range(5)]
        cols = [[m[r * 5 + c] for r in range(5)] for c in range(5)]
        if any(x < 3 for L in rows + cols for x in runs(L)):
            continue
        whites = [i for i in range(25) if not m[i]]
        seen, st = {whites[0]}, [whites[0]]
        while st:
            i = st.pop()
            r, c = divmod(i, 5)
            for dr, dc in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                rr, cc = r + dr, c + dc
                j = rr * 5 + cc
                if 0 <= rr < 5 and 0 <= cc < 5 and not m[j] and j not in seen:
                    seen.add(j)
                    st.append(j)
        if len(seen) == len(whites):
            res.append(tuple(m))
    return res


def slots(m):
    """The words of a shape: across first, then down, each in reading order
    of its first square - the order the app derives from the grid too."""
    acr, dwn = [], []
    for r in range(5):
        c = 0
        while c < 5:
            if m[r * 5 + c]:
                c += 1
                continue
            s = c
            while c < 5 and not m[r * 5 + c]:
                c += 1
            if c - s >= 3:
                acr.append(tuple(r * 5 + k for k in range(s, c)))
    for c in range(5):
        r = 0
        while r < 5:
            if m[r * 5 + c]:
                r += 1
                continue
            s = r
            while r < 5 and not m[r * 5 + c]:
                r += 1
            if r - s >= 3:
                dwn.append(tuple(k * 5 + c for k in range(s, r)))
    dwn.sort(key=lambda s: s[0])
    return acr + dwn


# How often each shape is tried: the open ones make the better puzzles, and
# the short words are the scarce ones (about 200 in Spanish and German), so
# a shape with many three-letter words is tried less.
def weight(m):
    n3 = sum(1 for s in slots(m) if len(s) == 3)
    base = {0: 4, 2: 7, 4: 5, 6: 2, 8: 1}[sum(m)]
    return base * (1.0 if n3 <= 2 else 0.5 if n3 <= 4 else 0.15)


# ---------------------------------------------------------------- lexicon

def letters_ok(lang, w):
    allowed = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ')
    if lang == 'es':
        allowed.add('Ñ')
    return all(ch in allowed for ch in w)


def load_lex(lang, quiet=False):
    lex, bad = {}, []
    drop = set()
    p = os.path.join(LEX, lang + '_drop.txt')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            line = line.split('#')[0].strip()
            if line:
                drop.add(line.upper())
    for part in ('5', '34'):
        p = os.path.join(LEX, '%s_%s.tsv' % (lang, part))
        if not os.path.exists(p):
            continue
        for n, line in enumerate(open(p, encoding='utf-8'), 1):
            line = unicodedata.normalize('NFC', line.rstrip('\n'))
            if not line.strip():
                continue
            f = line.split('\t')
            if len(f) < 2:
                bad.append((p, n, 'fields'))
                continue
            w, clue = f[0].strip().upper(), f[1].strip()
            if w in drop:
                continue
            if not (3 <= len(w) <= 5) or not letters_ok(lang, w):
                bad.append((p, n, 'word ' + w))
                continue
            if not clue or len(clue) > CLUE_MAX:
                bad.append((p, n, 'clue length %d' % len(clue)))
                continue
            if fold(w) in fold(clue).upper().replace(' ', ''):
                # the answer inside its clue (ignoring accents)
                if fold(w) in [fold(x).upper() for x in clue.replace('-', ' ').split()]:
                    bad.append((p, n, 'answer in clue ' + w))
                    continue
            if w in lex:
                continue
            lex[w] = clue
    if bad and not quiet:
        print('%s: %d lines refused' % (lang, len(bad)), file=sys.stderr)
        for b in bad[:12]:
            print('   %s:%d %s' % (os.path.basename(b[0]), b[1], b[2]), file=sys.stderr)
    return lex


def fold(s):
    s = s.replace('Ñ', '\x01').replace('ñ', '\x02')
    s = ''.join(ch for ch in unicodedata.normalize('NFD', s) if unicodedata.category(ch) != 'Mn')
    return s.replace('\x01', 'Ñ').replace('\x02', 'ñ')


class Index:
    """Words by length and by letter at a position; a pattern's matches are
    cached, since the same few patterns come back all the time."""
    def __init__(self, words):
        self.by = {}
        self.at = {}
        self.cache = {}
        self.lists = {}
        for w in words:
            self.by.setdefault(len(w), set()).add(w)
            for i, ch in enumerate(w):
                self.at.setdefault((len(w), i, ch), set()).add(w)
        self.by = {k: frozenset(v) for k, v in self.by.items()}
        self.at = {k: frozenset(v) for k, v in self.at.items()}

    def match(self, pat):
        key = tuple(pat)
        r = self.cache.get(key)
        if r is not None:
            return r
        s = None
        for i, ch in enumerate(pat):
            if ch:
                t = self.at.get((len(pat), i, ch))
                if not t:
                    s = frozenset()
                    break
                s = t if s is None else s & t
                if not s:
                    break
        r = self.by.get(len(pat), frozenset()) if s is None else s
        if len(self.cache) > 400000:
            self.cache.clear()
            self.lists.clear()
        self.cache[key] = r
        return r

    def as_list(self, pat):
        key = tuple(pat)
        r = self.lists.get(key)
        if r is None:
            r = self.lists[key] = sorted(self.match(pat))
        return r


# ---------------------------------------------------------------- filler

def fill(ix, m, rng, uses, banned, budget):
    sl = slots(m)
    grid = [None] * 25
    used = set()
    nodes = [0]

    def rec(rem):
        nodes[0] += 1
        if nodes[0] > budget:
            return False
        if not rem:
            return True
        # the most constrained word first (counted without the bans: cheap)
        best, bn = None, None
        for s in rem:
            n = len(ix.match([grid[i] for i in s]))
            if best is None or n < bn:
                best, bn = s, n
                if n == 0:
                    return False
        pool = ix.as_list([grid[i] for i in best])
        if len(pool) > 150:
            pool = rng.sample(pool, 150)
        bc = [w for w in pool if w not in used and w not in banned]
        # at random, the less used a little ahead: sorted by use, the end of
        # the year would try nothing but the awkward words nobody used (the
        # caps of RECENT and MAXUSE are what spread the words)
        bc.sort(key=lambda w: rng.random() + 0.25 * uses.get(w, 0))
        for w in bc[:30]:
            old = [grid[i] for i in best]
            for i, ch in zip(best, w):
                grid[i] = ch
            used.add(w)
            rest = [s for s in rem if s is not best]
            done, okk = [], True
            for s in rest:
                pat = [grid[i] for i in s]
                if all(pat):
                    ww = ''.join(pat)
                    if ww in used or ww in banned or ww not in ix.by.get(len(ww), ()):
                        okk = False
                        break
                    used.add(ww)
                    done.append(ww)
                elif not ix.match(pat):
                    okk = False
                    break
            if okk and rec([s for s in rest if not all(grid[i] for i in s)]):
                return True
            for ww in done:
                used.discard(ww)
            used.discard(w)
            for i, ch in zip(best, old):
                grid[i] = ch
        return False

    if rec(sl):
        return grid, sl
    return None


def tokens(clue):
    return set(re.findall(r'[A-ZÑ]+', fold(clue).upper()))


def gives_away(words, lex):
    """A clue that names another answer of the same grid. Only answers of
    four letters or more: the short ones (UNA, LOS, THE, DER) are in half
    the clues anyway, and a three-letter word gives little away."""
    ws = {w for w in words if len(w) >= 4}
    for w in words:
        if ws & tokens(lex[w]) - {w}:
            return True
    return False


def generate(lang, count, seed, quiet=False):
    lex = load_lex(lang, quiet)
    rng = random.Random('%s-%d' % (lang, seed))
    shapes = masks()
    wts = [weight(m) for m in shapes]
    uses, last = {}, {}
    out = []
    tries = 0
    t0 = time.time()
    if not lex:
        return lex, out
    ix, ix_n = None, -1
    recent, maxuse = dict(RECENT), dict(MAXUSE)
    misses = 0
    while len(out) < count and tries < count * 60:
        tries += 1
        n = len(out)
        if misses >= 300:
            # stuck at the end of the year: the caps give a little
            recent = {k: max(5, v * 3 // 4) for k, v in recent.items()}
            maxuse = {k: v + 1 for k, v in maxuse.items()}
            misses, ix_n = 0, -1
            if not quiet:
                print('  %s at %d: caps eased to %s %s' % (lang, n, recent, maxuse), file=sys.stderr)
        if ix_n != n:
            # the index holds only the words allowed now, so that the
            # filler's "most constrained word" counts what it may really use
            banned = {w for w, k in last.items() if n - k < recent[len(w)]} | \
                     {w for w, u in uses.items() if u >= maxuse[len(w)]}
            ix, ix_n = Index([w for w in lex if w not in banned]), n
        m = rng.choices(shapes, wts)[0]
        r = fill(ix, m, rng, uses, set(), 3000)
        if not r:
            misses += 1
            continue
        grid, sl = r
        words = [''.join(grid[i] for i in s) for s in sl]
        if gives_away(words, lex):
            misses += 1
            continue
        misses = 0
        for w in words:
            uses[w] = uses.get(w, 0) + 1
            last[w] = n
        out.append((m, grid, sl, words))
        if not quiet and len(out) % 50 == 0:
            print('  %s %d puzzles, %d tries, %.0f s' % (lang, len(out), tries, time.time() - t0), file=sys.stderr)
    return lex, out


# ---------------------------------------------------------------- the pack

def enc_letter(ch):
    return 0xD1 if ch == 'Ñ' else ord(ch)


def build(count, seed, outp):
    langs = []
    for lang in LANGS:
        lex, puz = generate(lang, count, seed)
        if not puz:
            print('%s: no lexicon, left out' % lang, file=sys.stderr)
            continue
        print('%s: %d words in the lexicon, %d puzzles' % (lang, len(lex), len(puz)), file=sys.stderr)
        langs.append((lang, lex, puz))
    head = 8 + 24 * len(langs)
    blobs, entries = [], []
    off = head
    for lang, lex, puz in langs:
        clue_id, clues = {}, []
        recs = bytearray()
        for m, grid, sl, words in puz:
            ids = []
            for w in words:
                if w not in clue_id:
                    clue_id[w] = len(clues)
                    clues.append(lex[w])
                ids.append(clue_id[w])
            g = bytes(0 if m[i] else enc_letter(grid[i]) for i in range(25))
            r = g + bytes([len(ids)]) + struct.pack('<10H', *(ids + [0] * (MAXW - len(ids)))) + b'\0\0'
            assert len(r) == REC
            recs += r
        text = bytearray()
        idx = []
        for c in clues:
            idx.append(len(text))
            text += c.encode('utf-8')
        idx.append(len(text))
        cidx = struct.pack('<%dI' % len(idx), *idx)
        p_off = off
        ci_off = p_off + len(recs)
        ct_off = ci_off + len(cidx)
        off = ct_off + len(text)
        entries.append(struct.pack('<2sHIIIII', lang.encode(), len(puz), zlib.crc32(bytes(recs)), p_off, len(clues), ci_off, ct_off))
        blobs.append(bytes(recs) + cidx + bytes(text))
    data = b'CRPK' + struct.pack('<BBH', 1, len(langs), REC) + b''.join(entries) + b''.join(blobs)
    os.makedirs(os.path.dirname(os.path.abspath(outp)), exist_ok=True)
    with open(outp, 'wb') as f:
        f.write(data)
    print('%s: %d bytes' % (outp, len(data)), file=sys.stderr)


def read_pack(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'CRPK'
    ver, nl, rec = struct.unpack_from('<BBH', d, 4)
    langs = {}
    for i in range(nl):
        code, n, ed, po, nc, cio, cto = struct.unpack_from('<2sHIIIII', d, 8 + 24 * i)
        langs[code.decode()] = (n, po, nc, cio, cto)
    return d, rec, langs


def show(path, lang, first, n):
    d, rec, langs = read_pack(path)
    np_, po, nc, cio, cto = langs[lang]
    for k in range(first, min(first + n, np_)):
        r = d[po + k * rec: po + (k + 1) * rec]
        g = r[:25]
        nw = r[25]
        ids = struct.unpack_from('<10H', r, 26)
        m = [0 if x else 1 for x in g]
        sl = slots(m)
        print('#%d' % k)
        for row in range(5):
            print('   ' + ' '.join('#' if not g[row * 5 + c] else ('Ñ' if g[row * 5 + c] == 0xD1 else chr(g[row * 5 + c])) for c in range(5)))
        num = numbers(m)
        nacr = sum(1 for s in sl if s[1] - s[0] == 1)
        for j, s in enumerate(sl[:nw]):
            a, b = struct.unpack_from('<II', d, cio + 4 * ids[j])
            clue = d[cto + a: cto + b].decode('utf-8')
            word = ''.join('Ñ' if g[i] == 0xD1 else chr(g[i]) for i in s)
            print('   %2d%s %-6s %s' % (num[s[0]], 'H' if j < nacr else 'V', word, clue))


def numbers(m):
    num, n = {}, 0
    sl = slots(m)
    starts = sorted({s[0] for s in sl})
    for st in starts:
        n += 1
        num[st] = n
    return num


def stats():
    for lang in LANGS:
        lex = load_lex(lang)
        by = {}
        for w in lex:
            by[len(w)] = by.get(len(w), 0) + 1
        print(lang, len(lex), sorted(by.items()))


if __name__ == '__main__':
    a = sys.argv[1:]
    if '--lex' in a:
        LEX = a[a.index('--lex') + 1]
    if not a or a[0] == 'build':
        def opt(name, dflt):
            return a[a.index(name) + 1] if name in a else dflt
        build(int(opt('--count', 366)), int(opt('--seed', 1)),
              opt('--out', os.path.join(HERE, '..', 'assets', 'crucigrama.pak')))
    elif a[0] == 'show':
        show(a[1], a[2], int(a[3]), int(a[4]) if len(a) > 4 else 1)
    elif a[0] == 'stats':
        stats()
    else:
        print(__doc__)
