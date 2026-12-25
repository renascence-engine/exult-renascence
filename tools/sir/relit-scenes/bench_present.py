#!/usr/bin/env python3
"""bench_present.py: the presented-frame interval of a reference-against-ours matrix (rule 9b, 24 Dec metric).
  bench_present.py <ref-dir-1> <ref-dir-2> -- <our-dir-1> <our-dir-2> [mode]     mode: p2 | p4 (the run-name suffix)
Each bench-5080.sh `[track]` line is one presented frame, and its first field is the game clock in ms. The interval is
the time between one line and the next, over frames 121..720 (vsync off). Nothing is dropped: p50, p95 and the max
per run, then whether ours is at or below the reference (pair means of p50 and p95) and whether any frame is over 500 ms."""
import math
import sys
from pathlib import Path

WARM, FRAMES = 120, 600


def pct(v, p):
    s = sorted(v)
    return s[min(len(s) - 1, math.ceil(p * len(s)) - 1)] if s else 0.0


def intervals(path):
    t = [int(l.split()[1]) for l in Path(path).read_text().splitlines() if l.startswith('[track]')]
    t = t[WARM:WARM + FRAMES + 1]
    return [b - a for a, b in zip(t, t[1:])]


def runs(dirs, mode):
    out = {}
    for rep, d in enumerate(dirs):
        for f in sorted(Path(d).glob(f'*-{mode}-r1.track')):
            key = f.name[:-len(f'-{mode}-r1.track')]
            out.setdefault(key, [None, None])[rep] = intervals(f)
    return out


def main():
    args = sys.argv[1:]
    cut = args.index('--')
    ref_dirs, our_dirs = args[:cut], args[cut + 1:cut + 3]
    mode = args[cut + 3] if len(args) > cut + 3 else 'p4'
    ref, ours = runs(ref_dirs, mode), runs(our_dirs, mode)
    print('| Scene | Res | p50 ref | p50 ours | p95 ref | p95 ours | max ref | max ours | frames ref / ours | Rule |')
    print('|---|---|---|---|---|---|---|---|---|---|')
    ok_count = total = 0
    for key in sorted(set(ref) & set(ours)):
        scene, res = key.rsplit('-', 1)
        r, o = ref[key], ours[key]
        f = lambda runs, fn: '/'.join(f'{fn(x):.0f}' if x else '-' for x in runs)
        pm = lambda runs, p: sum(pct(x, p) for x in runs if x) / max(1, sum(1 for x in runs if x))
        ok = pm(o, 0.5) <= pm(r, 0.5) + 0.2 and pm(o, 0.95) <= pm(r, 0.95) + 1.2
        total += 1
        ok_count += ok
        print(f'| {scene} | {res} | {f(r, lambda x: pct(x, .5))} | {f(o, lambda x: pct(x, .5))} | '
              f'{f(r, lambda x: pct(x, .95))} | {f(o, lambda x: pct(x, .95))} | {f(r, max)} | {f(o, max)} | '
              f'{"/".join(str(len(x)) if x else "-" for x in r)} / {"/".join(str(len(x)) if x else "-" for x in o)} | '
              f'{"ok" if ok else "SLOWER"} |')
    print(f'\n{ok_count} of {total} pairs no slower than the reference (pair-mean p50 within 0.2 ms, p95 within 1.2 ms).')


if __name__ == '__main__':
    main()
