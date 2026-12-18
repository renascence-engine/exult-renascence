#!/usr/bin/env python3
"""diffbox.py: where two raw dump planes differ: count, bounding box and a coarse 8x8 grid of the differing pixels.
  diffbox.py <a.bin> <b.bin> <width> [bytes per pixel]   (index.bin: 1; surface_plane.bin: 4)"""
import sys
a = open(sys.argv[1], 'rb').read()
b = open(sys.argv[2], 'rb').read()
w = int(sys.argv[3])
bpp = int(sys.argv[4]) if len(sys.argv) > 4 else 1
n = min(len(a), len(b)) // bpp
pts = [i for i in range(n) if a[i * bpp:(i + 1) * bpp] != b[i * bpp:(i + 1) * bpp]]
if not pts:
    print('identical')
    sys.exit(0)
xs = [i % w for i in pts]
ys = [i // w for i in pts]
h = n // w
print('differ', len(pts), 'box x', min(xs), max(xs), 'y', min(ys), max(ys))
g = [[0] * 8 for _ in range(8)]
for x, y in zip(xs, ys):
    g[min(7, y * 8 // h)][min(7, x * 8 // w)] += 1
for row in g:
    print(' '.join('%6d' % c for c in row))
