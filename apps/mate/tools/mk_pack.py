#!/usr/bin/env python3
"""
Builds mate.pak, Mate en dos's puzzles, from the Lichess puzzle database.

The database is CC0 (https://database.lichess.org/#puzzles: "Database exports
are released under the Creative Commons CC0 license"). Its CSV has one puzzle
a line:

    PuzzleId,FEN,Moves,Rating,RatingDeviation,Popularity,NbPlays,Themes,GameUrl,OpeningTags,DailyDate

FEN is the position BEFORE the opponent's move; Moves (UCI) starts with that
move, then the solution, the player's and the defence's in turn.

The file is 310 MB compressed and sorted by puzzle id, which is random, so its
first lines are a fair sample. Reading the first 800 000 is plenty and costs
about 40 MB of download:

    curl -sL https://database.lichess.org/lichess_db_puzzle.csv.zst \
        | zstd -dc | head -n 800001 > sample.csv
    python3 apps/mate/tools/mk_pack.py sample.csv sim/sim_fs/apps/mate.pak

(a .csv.zst is read through zstd too). Only well-liked, well-played puzzles
with a settled rating are taken (popularity >= 85, >= 300 plays, rating
deviation <= 90), then:

    set 0  mate in 1     800   spread over the rating range, easiest first
    set 1  mate in 2    1200
    set 2  mate in 3     800
    set 3  tactics      1600   no mate in 1-3, at most 8 moves, an even number
                               a band of 100 points from 600 to 2700
    set 4  daily         366   mate in 2, popularity >= 92, 1300..2000,
                               shuffled with a fixed seed, none from set 1

The pack (all little-endian):

    0   'MTPK', u8 version 1, u8 record size 56, u16 sets (5)
    8   per set: u32 first record, u32 count            (5 x 8 bytes)
    48  u32 puzzles in the source sample, u32 build date yyyymmdd, 8 spare
    64  records, 56 bytes each:
        0   u64 occupancy, bit = square (a1 = 0, h1 = 7, a8 = 56)
        8   16 bytes of pieces, a nibble each in the order of the set bits,
            low nibble first: 1-6 white P N B R Q K, 9-14 black
        24  u8 flags: bit 0 black to move (in the FEN), bits 1-4 castling KQkq
        25  u8 en passant file + 1 (0 none)
        26  u16 rating
        28  u16 themes (THEMES below, bit = index)
        30  u8 moves (the opponent's first included, 2..8), u8 spare
        32  8 x u16 moves: from | to << 6 | promotion << 12 (0 none, 1 N 2 B 3 R 4 Q)
        48  5 bytes of the Lichess id, 3 spare
"""
import csv
import datetime
import io
import random
import struct
import subprocess
import sys

REC = 56
THEMES = ['mate', 'fork', 'pin', 'skewer', 'sacrifice', 'discoveredAttack',
          'promotion', 'endgame', 'backRankMate', 'smotheredMate', 'deflection',
          'attraction', 'hangingPiece', 'doubleCheck', 'enPassant', 'castling']
PIECE = {'P': 1, 'N': 2, 'B': 3, 'R': 4, 'Q': 5, 'K': 6}
PROMO = {'': 0, 'n': 1, 'b': 2, 'r': 3, 'q': 4}


def sq(name):
    return (ord(name[0]) - 97) + 8 * (ord(name[1]) - 49)


def encode(row):
    fen = row['FEN'].split()
    occ = 0
    pieces = {}
    rank = 7
    for part in fen[0].split('/'):
        f = 0
        for ch in part:
            if ch.isdigit():
                f += int(ch)
            else:
                s = rank * 8 + f
                occ |= 1 << s
                pieces[s] = PIECE[ch.upper()] | (0 if ch.isupper() else 8)
                f += 1
        rank -= 1
    nib = [pieces[s] for s in sorted(pieces)]
    if len(nib) > 32:
        return None
    nib += [0] * (32 - len(nib))
    pb = bytes(nib[i] | nib[i + 1] << 4 for i in range(0, 32, 2))
    flags = 1 if fen[1] == 'b' else 0
    for i, c in enumerate('KQkq'):
        if c in fen[2]:
            flags |= 2 << i
    ep = 0 if fen[3] == '-' else ord(fen[3][0]) - 96
    moves = row['Moves'].split()
    if not 2 <= len(moves) <= 8:
        return None
    mv = [sq(m[0:2]) | sq(m[2:4]) << 6 | PROMO[m[4:5]] << 12 for m in moves]
    mv += [0] * (8 - len(mv))
    th = 0
    tags = row['Themes'].split()
    for i, t in enumerate(THEMES):
        if t in tags:
            th |= 1 << i
    rid = row['PuzzleId'].encode()[:5].ljust(5, b'\0')
    rec = (struct.pack('<Q', occ) + pb + struct.pack('<BBHHBB', flags, ep, int(row['Rating']), th, len(moves), 0)
           + struct.pack('<8H', *mv) + rid + b'\0\0\0')
    assert len(rec) == REC
    return rec


def spread(rows, n):
    """n rows evenly spaced over rows sorted by rating, easiest first"""
    rows = sorted(rows, key=lambda r: int(r['Rating']))
    if len(rows) <= n:
        return rows
    return [rows[(i * (len(rows) - 1)) // (n - 1)] for i in range(n)]


def by_bands(rows, n, lo=600, hi=2700, band=100):
    bands = {}
    for r in rows:
        b = int(r['Rating']) // band * band
        if lo <= b < hi:
            bands.setdefault(b, []).append(r)
    keys = sorted(bands)
    each = n // len(keys)
    out = []
    rng = random.Random(7)
    for b in keys:
        rng.shuffle(bands[b])
        out += bands[b][:each]
    left = [r for b in keys for r in bands[b][each:]]
    rng.shuffle(left)
    out += left[:n - len(out)]
    return sorted(out, key=lambda r: int(r['Rating']))


def open_csv(path):
    if path.endswith('.zst'):
        p = subprocess.Popen(['zstd', '-dc', path], stdout=subprocess.PIPE)
        return io.TextIOWrapper(p.stdout, encoding='utf-8')
    return open(path, encoding='utf-8')


def main():
    if len(sys.argv) != 3:
        sys.exit('usage: mk_pack.py <lichess_db_puzzle.csv[.zst]> <out mate.pak>')
    mates = {1: [], 2: [], 3: []}
    tactics = []
    total = 0
    for r in csv.DictReader(open_csv(sys.argv[1])):
        total += 1
        if int(r['Popularity']) < 85 or int(r['NbPlays']) < 300 or int(r['RatingDeviation']) > 90:
            continue
        tags = r['Themes'].split()
        n = len(r['Moves'].split())
        hit = False
        for k in (1, 2, 3):
            if 'mateIn%d' % k in tags and n == 2 * k:
                mates[k].append(r)
                hit = True
        if not hit and n <= 8 and not any('mateIn%d' % k in tags for k in (1, 2, 3)):
            tactics.append(r)

    sets = [spread(mates[1], 800), spread(mates[2], 1200), spread(mates[3], 800), by_bands(tactics, 1600)]
    used = {r['PuzzleId'] for s in sets for r in s}
    daily = [r for r in mates[2] if r['PuzzleId'] not in used and int(r['Popularity']) >= 92
             and 1300 <= int(r['Rating']) <= 2000]
    daily.sort(key=lambda r: r['PuzzleId'])
    random.Random(2026).shuffle(daily)
    sets.append(daily[:366])

    recs = []
    table = []
    for s in sets:
        first = len(recs)
        for r in s:
            e = encode(r)
            if e:
                recs.append(e)
        table.append((first, len(recs) - first))
    head = b'MTPK' + struct.pack('<BBH', 1, REC, len(sets))
    for first, count in table:
        head += struct.pack('<II', first, count)
    today = int(datetime.date.today().strftime('%Y%m%d'))
    head += struct.pack('<II', total, today) + b'\0' * 8
    assert len(head) == 64
    with open(sys.argv[2], 'wb') as f:
        f.write(head)
        f.write(b''.join(recs))
    names = ['mate in 1', 'mate in 2', 'mate in 3', 'tactics', 'daily']
    for name, (first, count), s in zip(names, table, sets):
        rt = [int(r['Rating']) for r in s]
        print('%-10s %5d  rating %d..%d' % (name, count, min(rt), max(rt)))
    print('%d puzzles read, %d in the pack, %d bytes' % (total, len(recs), 64 + REC * len(recs)))


if __name__ == '__main__':
    main()
