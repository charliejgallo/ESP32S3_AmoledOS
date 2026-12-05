#!/usr/bin/env python3
"""
Builds palabra.pak, Palabra's words, for Spanish, English and German.

Two kinds of source, both free:

  * the spell-checking dictionaries LibreOffice ships (Hunspell .aff + .dic),
    which say what a word IS. Every five-letter form they generate is an
    accepted guess:
        es  es_ES  RLA-ES, GPLv3+ / LGPLv3+ / MPL 1.1+ (any of the three)
        en  en_US  SCOWL size 60, the SCOWL licence (permissive, MIT-like)
        de  de_DE_frami  igerman98 + frami, GPL v2 or v3
  * the OpenSubtitles 2018 frequency lists of hermitdave/FrequencyWords
    (CC BY-SA 4.0), which say how COMMON a word is. The solutions are the
    most frequent base forms (the dictionary's own entries: singular nouns,
    infinitives, adjectives as they are listed), with names, offensive words
    and a few oddities taken out by hand (BLOCK below).

Download (about 8 MB):

    B=https://raw.githubusercontent.com/LibreOffice/dictionaries/master
    F=https://raw.githubusercontent.com/hermitdave/FrequencyWords/master/content/2018
    mkdir src && cd src
    for f in es/es_ES en/en_US de/de_DE_frami; do
        curl -sO $B/$f.aff; curl -sO $B/$f.dic; done
    for l in es en de; do curl -sO $F/$l/${l}_50k.txt; done
    cd .. && python3 apps/palabra/tools/mk_pack.py src apps/palabra/assets/palabra.pak

With --lists DIR it also writes <lang>_sol.txt and <lang>_acc.txt there, to
read what came out.

The letters. One alphabet for the three languages, five bits a letter:
1..26 a..z, 27 n-tilde, 28 a-umlaut, 29 o-umlaut, 30 u-umlaut. Spanish keeps
the n-tilde as a letter of its own and drops the accent of a vowel (as every
Spanish word game does: ARBOL is the guess, the solution is shown as ARBOL
with its accent at the end); German keeps the umlauts as letters and writes
the sharp s as SS, as it is written in capitals (WEISS, SPASS).

The pack (all little-endian):

    0   'PALB', u8 version 1, u8 languages (3), u16 spare
    8   per language, 32 bytes:
          char code[4] ("es\\0\\0"), u32 solutions offset, u32 solutions,
          u32 accepted offset, u32 accepted, 12 spare
    104 the lists, u32 a word:
          bits 0..24   five letters, the first in bits 0..4
          bits 25..27  (solutions only) 1 + the position of the vowel that
                       carries an acute accent in Spanish, 0 none
        solutions: in the order of the days (shuffled with a fixed seed)
        accepted:  sorted by the 25-bit code, solutions included
"""
import collections
import os
import random
import re
import struct
import sys
import unicodedata

LANGS = [
    # code, dic base name, encoding, frequency list, solutions wanted
    ('es', 'es_ES', 'utf-8', 'es_50k.txt', 700),
    ('en', 'en_US', 'utf-8', 'en_50k.txt', 1000),
    ('de', 'de_DE_frami', 'latin-1', 'de_50k.txt', 850),
]

ALPHA = 'abcdefghijklmnopqrstuvwxyz' + 'ñäöü'
CODE = {c: i + 1 for i, c in enumerate(ALPHA)}

# Taken out of the solutions (they stay accepted guesses unless they are
# offensive, then they go from both). Names, offensive or crude words,
# abbreviations, foreign words, and forms too odd for a daily word.
BLOCK = {
    'es': set("""
        henry maria pedro diana diego carla bruno romeo marta jorge dante milan
        simon ramon luisa colon celia apolo nobel siria tesla kappa belen guido
        congo malta jerez silva weber leila volvo neron roque mingo siena tamil
        argel mauro mirza greco hanzo sansa roman babel sajon cesar japon marte
        green grand flash suite sport voila hippy rouge
        joder perra zorra porno polla verga cagar porro orgia judio judia indio
        negro negra gorda golfa cerda ostia ojete vulva nalga fecal pezon enema
        braga facha mamon mamar mason gueto porra hecha podre fusco longo cilla
        trena logar mongo impio checo vasco iraní irani belga persa sueco suizo
        turco arabe celta sirio corso ester nacho maese omiso semen
        """.split()),
    'en': set("""
        gonna wanna gotta kinda outta gimme dunno innit howdy haven sighs bleep
        peter harry jimmy billy bobby roger maria smith jenny penny chuck terry
        robin molly carol sally teddy mason kitty holly randy sandy sonny daisy
        homer romeo woody drake patty piper willy fanny marge dolly wally hogan
        finch fritz paddy poppy frank grant china japan dutch trump belle
        bitch whore pussy nigga penis prick sperm horny queer gypsy booty fatty
        negro butch moron balls slave tramp sarge psych intel senor mamma corps
        women goods woods kinds genes paths jeans screw booze idiot urine vomit
        rabbi kiddo mommy mummy sonic semen lynch porno fatso mammy bosom patsy
        sully gabby hubby pasha stein chemo padre golly naked sexy
        """.split()),
    'de': set("""
        jungs hände pläne gäste daten orten ärzte mäuse väter wölfe nägel äpfel
        läden räder säcke fäden sätze läuse gänse güter viren töpfe röcke särge
        körbe köche böden häfen tänze möpse namen erden
        wirst getan wären beeil solle kämen bläst geübt dritt viert zweit letzt
        wäret unsre derer welch solch manch selbe
        party drink story happy super coach times first check clean power tower
        shirt suite diner lobby saint champ sound image joint crack break lunch
        blues flyer storm board stick prime snack comic twist event thing touch
        crash fight label email stunt match after trust trend smart biker strip
        swing spray tough human roses flash model spike level alias
        tokio cäsar georg oskar jakob costa willi lukas jaffa gaius irina franc
        klara paolo katja horst asien inder athen kairo marko tanja magda gerda
        pippi nizza koran kalle ilona malmö vinci athos hagen artus benno luise
        nicki björn milos vista rhein troja sissi donau kenia thorn katia faber
        jemen maxim stasi osama mille latex olymp jüdin russe brite römer
        arsch nutte penis fotze neger lesbe luder köter porno hoden titte dildo
        tunte memme hasch busen orgie mieze idiot kacke
        tilly bader varus alina helge minna adria kemal holle squaw massa parma
        sahib genua corso eugen fanta göran arier schah stäbe bärte täler mägen
        hähne hälse tanga outen untat darts input popel skier ärmer intim
        """.split()),
}
# out of the accepted guesses too: slurs
OFFENSIVE = {
    'es': set(),
    'en': {'nigga'},
    'de': {'neger'},
}


# ---------------------------------------------------------------- Hunspell

class Affix:
    __slots__ = ('kind', 'flag', 'cross', 'strip', 'add', 'cont', 'cond')


def read_aff(path, enc):
    flags = {}
    affixes = collections.defaultdict(list)
    flagmode = 'char'
    with open(path, encoding=enc, errors='replace') as f:
        lines = f.read().splitlines()
    i = 0
    while i < len(lines):
        p = lines[i].split()
        i += 1
        if not p or p[0].startswith('#'):
            continue
        if p[0] == 'FLAG':
            flagmode = {'UTF-8': 'char', 'long': 'long', 'num': 'num'}.get(p[1], 'char')
        elif p[0] in ('FORBIDDENWORD', 'ONLYINCOMPOUND', 'NEEDAFFIX', 'CIRCUMFIX', 'KEEPCASE'):
            flags[p[0]] = p[1]
        elif p[0] in ('PFX', 'SFX') and len(p) == 4 and p[3].isdigit():
            kind, flag, cross, n = p[0], p[1], p[2] == 'Y', int(p[3])
            for _ in range(n):
                q = lines[i].split()
                i += 1
                a = Affix()
                a.kind, a.flag, a.cross = kind, flag, cross
                a.strip = '' if q[2] == '0' else q[2]
                add = q[3]
                a.cont = ''
                if '/' in add:
                    add, a.cont = add.split('/', 1)
                a.add = '' if add == '0' else add
                cond = q[4] if len(q) > 4 else '.'
                rx = cond.replace('.', '.')
                a.cond = re.compile(('^' + rx) if kind == 'PFX' else (rx + '$')) if cond != '.' else None
                affixes[flag].append(a)
    return flags, affixes, flagmode


def split_flags(s, mode):
    if mode == 'long':
        return [s[i:i + 2] for i in range(0, len(s), 2)]
    if mode == 'num':
        return s.split(',')
    return list(s)


def expand(aff, dic, enc):
    """Yields (form, stem, is_stem, the entry's flags) for every word the
    dictionary accepts without compounding."""
    flags, affixes, mode = aff
    forbidden = flags.get('FORBIDDENWORD')
    onlycomp = flags.get('ONLYINCOMPOUND')
    needaff = flags.get('NEEDAFFIX')
    circum = flags.get('CIRCUMFIX')

    def apply(word, a):
        if a.kind == 'SFX':
            if a.strip and not word.endswith(a.strip):
                return None
            if a.cond and not a.cond.search(word):
                return None
            return word[:len(word) - len(a.strip)] + a.add
        if a.strip and not word.startswith(a.strip):
            return None
        if a.cond and not a.cond.search(word):
            return None
        return a.add + word[len(a.strip):]

    with open(dic, encoding=enc, errors='replace') as f:
        first = True
        for line in f:
            if first:
                first = False
                if line.strip().isdigit():
                    continue
            line = line.strip()
            if not line or line.startswith('#') or line.startswith('\t'):
                continue
            line = line.split('\t')[0].split(' ')[0]
            if '/' in line:
                word, fl = line.split('/', 1)
            else:
                word, fl = line, ''
            fl = split_flags(fl, mode)
            if forbidden in fl or onlycomp in fl:
                continue
            if needaff not in fl:
                yield word, word, True, fl
            sfx = [a for f in fl for a in affixes.get(f, []) if a.kind == 'SFX']
            pfx = [a for f in fl for a in affixes.get(f, []) if a.kind == 'PFX']
            sforms = []
            for a in sfx:
                w = apply(word, a)
                if w is None:
                    continue
                cf = split_flags(a.cont, mode)
                if onlycomp in cf:
                    continue
                is_circ = circum in cf
                if not is_circ and needaff not in cf:
                    yield w, word, False, fl
                sforms.append((w, a, is_circ))
                # a second suffix, by the continuation flags
                for f2 in cf:
                    for b in affixes.get(f2, []):
                        if b.kind != 'SFX':
                            continue
                        w2 = apply(w, b)
                        if w2 is not None and onlycomp not in split_flags(b.cont, mode):
                            if not is_circ:
                                yield w2, word, False, fl
            for p in pfx:
                pc = circum in split_flags(p.cont, mode)
                w = apply(word, p)
                if w is not None and not pc and needaff not in split_flags(p.cont, mode):
                    yield w, word, False, fl
                if not p.cross:
                    continue
                for w1, a, is_circ in sforms:
                    if not a.cross or is_circ != pc:
                        continue
                    w2 = apply(w1, p)
                    if w2 is not None:
                        yield w2, word, False, fl


# ------------------------------------------------------------ the letters

def fold(lang, w):
    """The word as the game spells it, or None if it cannot be spelled."""
    w = w.lower()
    if lang == 'es':
        out = []
        for c in w:
            if c == 'ñ':
                out.append(c)
                continue
            d = unicodedata.normalize('NFD', c)
            base = d[0]
            if base in 'aeiou' and len(d) > 1 and d[1] in '́̈':
                out.append(base)
            elif c in 'abcdefghijklmnopqrstuvwxyz':
                out.append(c)
            else:
                return None
        return ''.join(out)
    if lang == 'de':
        w = w.replace('ß', 'ss')
        return w if all(c in 'abcdefghijklmnopqrstuvwxyzäöü' for c in w) else None
    return w if all(c in 'abcdefghijklmnopqrstuvwxyz' for c in w) else None


def accent_pos(w):
    for i, c in enumerate(w.lower()):
        d = unicodedata.normalize('NFD', c)
        if len(d) > 1 and d[1] == '́':
            return i + 1
    return 0


def encode(w):
    v = 0
    for i, c in enumerate(w):
        v |= CODE[c] << (5 * i)
    return v


# ------------------------------------------------------------------ build

def build(lang, srcdir, dicname, enc, freqname, want, lists):
    aff = read_aff(os.path.join(srcdir, dicname + '.aff'), enc)
    accepted = set()
    stems = {}          # folded -> {spelling as written: [flags of each entry]}
    infl = collections.defaultdict(set)   # folded -> folded stems it inflects
    for form, stem, is_stem, fl in expand(aff, os.path.join(srcdir, dicname + '.dic'), enc):
        if len(form) < 4 or len(form) > 6:      # ß folds to ss
            continue
        if form.isupper() and len(form) > 1:
            continue        # abbreviations
        if form[0].isupper() and lang != 'de':
            continue        # names, in Spanish and English
        f = fold(lang, form)
        if not f or len(f) != 5:
            continue
        if f in OFFENSIVE[lang]:
            continue
        accepted.add(f)
        if is_stem:
            stems.setdefault(f, {}).setdefault(form, []).append(fl)
        else:
            infl[f].add(fold(lang, stem) or stem)

    raw = collections.Counter()
    with open(os.path.join(srcdir, freqname), encoding='utf-8') as fh:
        for line in fh:
            p = line.split()
            if len(p) == 2:
                raw[p[0]] += int(p[1])

    def base_form(f):
        """Is f a dictionary entry that is not also an inflection?"""
        other = infl[f] - {f}
        if lang == 'es':
            # a feminine (nueva, chica) is a word; a verb form or a plural is not
            if f.endswith('s') or any(o[-2:] in ('ar', 'er', 'ir') for o in other):
                return False
        elif other:
            return False        # also a form of another word (plural, -ed...)
        ent = stems[f]
        if lang == 'es':
            # irregular verb forms (estoy, hemos, hazlo) are entries without
            # flags; so are a few adverbs, let through by name
            if all(not fl for v in ent.values() for fl in v) and f not in ES_FLAGLESS_OK:
                return False
        if lang == 'de':
            # an irregular verb form is an entry with the conjugation flags
            # and without D/I, which only an infinitive carries
            for sp, v in ent.items():
                if sp[0].islower():
                    for fl in v:
                        if set(fl) & set('VWXYZ') and not set(fl) & set('DI'):
                            return False
            if f in NAMES:
                return False    # the English dictionary only knows it as a name
        return True

    # how common: the counts of the stem's own spellings (an accent counts:
    # tenia is not tenia with its accent)
    freq = {f: sum(raw[s.lower()] for s in v) for f, v in stems.items()}
    shown = {f: max(sorted(v), key=lambda w: raw[w.lower()]) for f, v in stems.items()}
    cands = [w for w in stems if freq[w] > 0 and w not in BLOCK[lang] and base_form(w)]
    cands.sort(key=lambda w: -freq[w])
    sol = cands[:want]
    stems = shown
    if lists:
        with open(os.path.join(lists, lang + '_sol.txt'), 'w') as fo:
            for w in sol:
                fo.write('%s %s %d\n' % (w, stems[w], freq[w]))
        with open(os.path.join(lists, lang + '_acc.txt'), 'w') as fo:
            fo.write('\n'.join(sorted(accepted)) + '\n')
        with open(os.path.join(lists, lang + '_next.txt'), 'w') as fo:
            for w in cands[want:want + 300]:
                fo.write('%s %s %d\n' % (w, stems[w], freq[w]))
    rnd = random.Random(20261204 + sum(map(ord, lang)))
    order = sorted(sol)
    rnd.shuffle(order)
    solw = []
    for w in order:
        acc = accent_pos(stems[w]) if lang == 'es' else 0
        solw.append(encode(w) | (acc << 25))
    accw = sorted(encode(w) for w in accepted)
    print('%s: %d accepted, %d solutions (of %d base forms in the frequency list)'
          % (lang, len(accw), len(solw), len(cands)))
    return solw, accw


NAMES = set()
ES_FLAGLESS_OK = {'ahora', 'nunca', 'antes', 'cerca', 'lejos', 'abajo', 'quiza', 'jamas',
                  'luego', 'tarde', 'hasta', 'desde', 'entre', 'mucho', 'menos', 'mismo'}


def main():
    args = sys.argv[1:]
    lists = None
    if '--lists' in args:
        i = args.index('--lists')
        lists = args[i + 1]
        del args[i:i + 2]
        os.makedirs(lists, exist_ok=True)
    srcdir, out = args
    # the names the English dictionary has (capitalised entries), folded
    with open(os.path.join(srcdir, 'en_US.dic'), encoding='utf-8') as f:
        for line in f:
            w = line.split('/')[0].strip()
            if w[:1].isupper() and not w.isupper():
                NAMES.add(w.lower())
    tables = []
    for lang, dicname, enc, freqname, want in LANGS:
        tables.append((lang,) + build(lang, srcdir, dicname, enc, freqname, want, lists))
    head = struct.pack('<4sBBH', b'PALB', 1, len(tables), 0)
    off = 8 + 32 * len(tables)
    body = b''
    for lang, solw, accw in tables:
        so = off + len(body)
        body += struct.pack('<%dI' % len(solw), *solw)
        ao = off + len(body)
        body += struct.pack('<%dI' % len(accw), *accw)
        head += struct.pack('<4sIIII12x', lang.encode(), so, len(solw), ao, len(accw))
    with open(out, 'wb') as f:
        f.write(head + body)
    print('%s: %d bytes' % (out, len(head) + len(body)))


if __name__ == '__main__':
    main()
