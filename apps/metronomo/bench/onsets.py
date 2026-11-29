#!/usr/bin/env python3
"""Where each click starts in what the simulator's speaker played.

    onsets.py <tap.raw> <rate> <bpm> [label]

<tap.raw> is AOS_SIM_SPK_TAP or AOS_SIM_TONE_TAP: raw 16-bit mono, every
sample the audio device was handed, silence included, so its index IS the
time the listener hears. Between clicks the stream is exactly zero, so a
click starts at the first non-zero sample after a run of zeros: no
threshold, no guess.

Prints, against the ideal grid started at the first click:
  drift   where the last click is against where it should be (ms), and
          that as a rate (ms per minute)
  jitter  the spread of the intervals (standard deviation and worst, ms)
"""
import struct, sys, statistics

def onsets(path, gap):
    data = open(path, 'rb').read()
    n = len(data) // 2
    x = struct.unpack('<%dh' % n, data[:n * 2])
    out, zeros = [], gap
    for i, v in enumerate(x):
        if v == 0:
            zeros += 1
        else:
            if zeros >= gap:
                out.append(i)
            zeros = 0
    return out, n

def main():
    path, rate, bpm = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
    label = sys.argv[4] if len(sys.argv) > 4 else path
    ideal = rate * 60.0 / bpm
    o, n = onsets(path, int(ideal * 0.4))
    if len(o) < 3:
        print('%s: %d clicks, nothing to measure' % (label, len(o)))
        return
    o = o[1:]                       # the first one may ride the device's start-up
    err = [((t - o[0]) - k * ideal) * 1000.0 / rate for k, t in enumerate(o)]
    iv = [(b - a) * 1000.0 / rate for a, b in zip(o, o[1:])]
    dev = [v - ideal * 1000.0 / rate for v in iv]
    mins = (o[-1] - o[0]) / rate / 60.0
    print('%s: %d clicks in %.1f min (%.1f s of audio) | drift %+.2f ms (%+.3f ms/min), worst %+.2f ms'
          ' | interval jitter sd %.3f ms, worst %+.2f ms'
          % (label, len(o), mins, n / rate, err[-1], err[-1] / mins if mins else 0,
             max(err, key=abs), statistics.pstdev(dev), max(dev, key=abs)))
    # The same clicks placed on the grid by rounding, for a run where some
    # were skipped on purpose (the underrun guard drops a tick that fell in
    # the gap): how many are missing, and how far each one is from its slot.
    k = [round((t - o[0]) / ideal) for t in o]
    g = [((t - o[0]) - kk * ideal) * 1000.0 / rate for t, kk in zip(o, k)]
    if k[-1] + 1 != len(o):
        print('%s on the grid: %d of %d slots missing | last %+.2f ms, worst %+.2f ms'
              ' (rounding: true only while every click is within half a beat)'
              % (label, k[-1] + 1 - len(o), k[-1] + 1, g[-1], max(g, key=abs)))

main()
