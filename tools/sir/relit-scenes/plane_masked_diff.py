#!/usr/bin/env python3
"""plane_masked_diff.py: classify where our G-buffer planes differ from a new reference, using the old reference.
  plane_masked_diff.py <old-ref-dir> <new-ref-dir> <ours-dir> [plane,...] [run-substring]
(default planes: surface_plane,normal_plane; run-substring e.g. __960x600 limits the runs)
Each dir holds capture runs (<run>/dump/*.bin and manifest.txt). Only pixels where all three index planes agree are
counted, minus a 6-pixel margin around any pixel whose index differs (actors drawn by code we have not ported).
For each counted pixel that differs from the new reference:
  kept     ours == old reference: upstream changed it, we did not (a family we left out, or not ported by decision)
  changed  ours != old reference: we changed it, differently from upstream (look here for defects)
Prints one line per run and a total per plane."""
import sys
from pathlib import Path

MARGIN = 6


def manifest(run):
    out = {}
    p = run / 'dump' / 'manifest.txt'
    if p.exists():
        for line in p.read_text().splitlines():
            f = line.split('\t')
            if len(f) >= 7 and f[1].endswith('.bin'):
                out[f[0]] = (f[1], int(f[3]), int(f[4]))
    return out


def read(run, name):
    return (run / 'dump' / f'{name}.bin').read_bytes()


def mask(old, new, ours, w, h):
    bad = bytearray(w * h)
    for i in range(min(len(old), len(new), len(ours), w * h)):
        if not (old[i] == new[i] == ours[i]):
            y, x = divmod(i, w)
            for yy in range(max(0, y - MARGIN), min(h, y + MARGIN + 1)):
                row = yy * w
                bad[row + max(0, x - MARGIN) : row + min(w, x + MARGIN + 1)] = b'\1' * (min(w, x + MARGIN + 1) - max(0, x - MARGIN))
    return bad


def main():
    old_d, new_d, ours_d = (Path(a) for a in sys.argv[1:4])
    planes = sys.argv[4].split(',') if len(sys.argv) > 4 and sys.argv[4] else ['surface_plane', 'normal_plane']
    only = sys.argv[5] if len(sys.argv) > 5 else ''
    total = {p: [0, 0, 0, 0] for p in planes}    # counted, match, kept, changed
    for run in sorted(d for d in ours_d.iterdir() if d.is_dir() and only in d.name):
        o, n = old_d / run.name, new_d / run.name
        mo, mn, mu = manifest(o), manifest(n), manifest(run)
        if 'index' not in mo or 'index' not in mn or 'index' not in mu:
            print(f'{run.name} SKIP (missing run or index)')
            continue
        _, w, h = mu['index']
        bad = mask(read(o, 'index'), read(n, 'index'), read(run, 'index'), w, h)
        parts = []
        for p in planes:
            if p not in mo or p not in mn or p not in mu:
                parts.append(f'{p} missing')
                continue
            a, b, c = read(o, p), read(n, p), read(run, p)
            bpp = len(c) // (w * h) if w * h else 0
            if bpp == 0 or len(a) != len(c) or len(b) != len(c):
                parts.append(f'{p} size')
                continue
            counted = match = kept = changed = 0
            for i in range(w * h):
                if bad[i]:
                    continue
                counted += 1
                s = slice(i * bpp, (i + 1) * bpp)
                if c[s] == b[s]:
                    match += 1
                elif c[s] == a[s]:
                    kept += 1
                else:
                    changed += 1
            t = total[p]
            t[0] += counted
            t[1] += match
            t[2] += kept
            t[3] += changed
            parts.append(f'{p} kept={kept} changed={changed} of {counted}')
        print(f'{run.name} ' + '; '.join(parts))
    for p, (counted, match, kept, changed) in total.items():
        pc = lambda v: 100.0 * v / counted if counted else 0.0
        print(f'TOTAL {p}: counted={counted} match={pc(match):.3f}% kept={pc(kept):.3f}% changed={pc(changed):.3f}%')


if __name__ == '__main__':
    main()
