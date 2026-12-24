#!/usr/bin/env python3
"""Check a memory-stall.sh result: the peak working set stays under a bound over the run, and no frame passes 500 ms.

Usage: memory-stall-check.py <run>.track [--max-mb 3072] [--max-frame-ms 500] [--min-frames 600]
Reads the `[track]` lines (tick in ms, then logic/paint/lights/present in us) and the `[mem]` lines (time, working set MB,
private MB). A frame's length is the larger of its tick gap and its logic+paint+lights+present time.
"""
import argparse
import sys
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('track', type=Path)
    ap.add_argument('--max-mb', type=int, default=3072)
    ap.add_argument('--max-frame-ms', type=int, default=500)
    ap.add_argument('--min-frames', type=int, default=600)
    a = ap.parse_args()
    lines = a.track.read_text().splitlines()
    track = [l.split() for l in lines if l.startswith('[track]')]
    mem = [l.split() for l in lines if l.startswith('[mem]')]
    ticks = [int(l[1]) for l in track]
    work = [sum(int(x) for x in l[l.index('us') + 1:l.index('us') + 5]) / 1000 for l in track]
    gaps = [b - a_ for a_, b in zip(ticks, ticks[1:])]
    longest = max([*gaps, *work], default=0)
    peak = max((int(m[2]) for m in mem), default=0)
    slow = sum(1 for g in gaps if g > a.max_frame_ms)
    print(f'frames {len(track)}, peak working set {peak} MB (bound {a.max_mb}), longest frame {longest:.0f} ms '
          f'(bound {a.max_frame_ms}), frames over the bound {slow}')
    ok = True
    if len(track) < a.min_frames:
        print(f'FAIL: only {len(track)} frames, need {a.min_frames}')
        ok = False
    if not mem:
        print('FAIL: no [mem] samples')
        ok = False
    if peak > a.max_mb:
        print(f'FAIL: peak working set {peak} MB over {a.max_mb} MB')
        ok = False
    if longest > a.max_frame_ms:
        print(f'FAIL: a frame took {longest:.0f} ms, over {a.max_frame_ms} ms')
        ok = False
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
