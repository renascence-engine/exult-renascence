#!/usr/bin/env python3
"""bench_pairs.py: the speed table of a reference-against-ours matrix (bench-5080.sh runs, `track` lines).
  bench_pairs.py <ref-dir-1> <ref-dir-2> -- <our-dir-1> <our-dir-2> [mode]     mode: p2 | p4 (the run-name suffix)
Corrected work time as in M3: logic + paint + lights + present, where paint counts 0 when it equals the frame before
(the track field keeps the last paint's cost), frames 121..720, frames over 500 ms dropped. Prints p50, p95 and mean per
run, the pair mean of the two repeats, and whether ours is at or below the reference's in p95 and mean."""
import math
import sys
from pathlib import Path

WARM, FRAMES = 120, 600


def pct(v, p):
    s = sorted(v)
    return s[min(len(s) - 1, math.ceil(p * len(s)) - 1)] if s else 0.0


def stats(path):
    lines = [l.split() for l in Path(path).read_text().splitlines() if l.startswith('[track]')]
    us = []
    last_paint = None
    for l in lines:
        i = l.index('us')
        logic, paint, lights, present = (int(x) for x in l[i + 1:i + 5])
        us.append((int(l[1]), logic, paint if paint != last_paint else 0, lights, present))
        last_paint = paint
    use = us[WARM:WARM + FRAMES]
    work = [(a[1] + a[2] + a[3] + a[4]) / 1000 for a in use]
    gaps = [b[0] - a[0] for a, b in zip(us[WARM:], us[WARM + 1:WARM + FRAMES + 1])]
    keep = [w for w, g in zip(work, gaps) if g <= 500 and w <= 500]    # (a 3 s present stall shows as work, and as the gap before it)
    dropped = len(work) - len(keep)
    return len(keep), pct(keep, .5), pct(keep, .95), sum(keep) / max(len(keep), 1), dropped


def main():
    a = sys.argv[1:]
    sep = a.index('--')
    refs, ours = a[:sep], a[sep + 1:sep + 3]
    mode = a[sep + 3] if len(a) > sep + 3 else 'p4'
    scenes = sorted({f.name.rsplit('-' + mode + '-r', 1)[0] for f in Path(refs[0]).glob('*.track')})
    print('| Scene | Res | p50 ref | p50 ours | p95 ref | p95 ours | mean ref | mean ours | p95 pair mean ref / ours | mean pair mean ref / ours | Rule |')
    print('|---|---|---|---|---|---|---|---|---|---|---|')
    bad = 0
    for sr in scenes:
        scene, res = sr.rsplit('-', 1)
        rr = [stats(Path(d) / f'{sr}-{mode}-r1.track') for d in refs]
        oo = [stats(Path(d) / f'{sr}-{mode}-r1.track') for d in ours]
        f = lambda xs, i: '/'.join('%.2f' % x[i] for x in xs)
        mean = lambda xs, i: sum(x[i] for x in xs) / len(xs)
        ok = mean(oo, 2) <= mean(rr, 2) and mean(oo, 3) <= mean(rr, 3)
        bad += not ok
        print(f'| {scene} | {res} | {f(rr, 1)} | {f(oo, 1)} | {f(rr, 2)} | {f(oo, 2)} | {f(rr, 3)} | {f(oo, 3)} | '
              f'{mean(rr, 2):.2f} / {mean(oo, 2):.2f} | {mean(rr, 3):.2f} / {mean(oo, 3):.2f} | {"ok" if ok else "SLOWER"} |')
        print(f'<!-- {sr}: frames dropped (over 500 ms) ref {[x[4] for x in rr]} ours {[x[4] for x in oo]} -->')
    print(f'\n{len(scenes) - bad} of {len(scenes)} pairs at or below the reference in p95 and mean.')


if __name__ == '__main__':
    main()
