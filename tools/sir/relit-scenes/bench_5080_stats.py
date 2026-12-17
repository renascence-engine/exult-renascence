#!/usr/bin/env python3
"""Table from bench-5080.sh output: p50/p95 of logic+paint+lights+present per run (frames 121..720 of the `track` lines)."""
import math, sys
from pathlib import Path

WARM, FRAMES = 120, 600

def pct(v, p):
    s = sorted(v)
    return s[min(len(s) - 1, math.ceil(p * len(s)) - 1)] if s else 0.0

def run_stats(path):
    lines = [l.split() for l in Path(path).read_text().splitlines() if l.startswith('[track]')]
    use = lines[WARM:WARM + FRAMES]
    ticks = [int(l[1]) for l in lines[WARM:WARM + FRAMES + 1]]
    us = [[int(x) for x in l[l.index('us') + 1:l.index('us') + 5]] for l in use]
    work = [sum(u) / 1000 for u in us]
    gaps = [b - a for a, b in zip(ticks, ticks[1:])]
    tiles = [int(l[l.index('tile') + 1]) for l in use]
    d = {'n': len(use), 'p50': pct(work, .5), 'p95': pct(work, .95), 'p99': pct(work, .99), 'max': max(work, default=0),
         'logic': pct([u[0] / 1000 for u in us], .5), 'paint': pct([u[1] / 1000 for u in us], .5),
         'lights': pct([u[2] / 1000 for u in us], .5), 'present': pct([u[3] / 1000 for u in us], .5),
         'gap50': pct(gaps, .5), 'gap95': pct(gaps, .95), 'moved': (max(tiles) - min(tiles)) if tiles else 0}
    d['fps'] = (len(gaps) * 1000 / sum(gaps)) if gaps and sum(gaps) else 0
    return d

if __name__ == '__main__':
    d = Path(sys.argv[1])
    print('run\tn\tp50\tp95\tp99\tmax\tlogic\tpaint\tlights\tpresent\tloop_p50\tloop_p95\tpasses/s\ttiles_moved')
    for f in sorted(d.glob('*.track')):
        s = run_stats(f)
        print(f"{f.stem}\t{s['n']}\t{s['p50']:.2f}\t{s['p95']:.2f}\t{s['p99']:.2f}\t{s['max']:.2f}\t{s['logic']:.2f}\t{s['paint']:.2f}\t{s['lights']:.2f}\t{s['present']:.2f}\t{s['gap50']}\t{s['gap95']}\t{s['fps']:.1f}\t{s['moved']}")
