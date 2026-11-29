#!/usr/bin/env python3
"""The timer modes' METRO_CSV: each beep call's distance from the ideal grid.

    calls.py <calls.csv> [label]
"""
import sys, statistics
rows = [l.split(',') for l in open(sys.argv[1]) if l.strip()]
err = [float(e) for _, e in rows]
d = [b - a for a, b in zip(err, err[1:])]
label = sys.argv[2] if len(sys.argv) > 2 else sys.argv[1]
print('%s: %d calls | last %+.1f ms off the grid, worst %+.1f ms | step sd %.2f ms, worst %+.2f ms'
      % (label, len(err), err[-1], max(err, key=abs), statistics.pstdev(d), max(d, key=abs)))
