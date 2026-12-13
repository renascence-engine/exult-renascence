#!/usr/bin/env python3
"""Render a before/after sheet from a hires_overlays flx: each sprite at game size (nearest, shown at 4x) and its 4x art.
  stills.py hires_overlays_si.flx out.png --static <STATIC>
"""
import argparse
import re
import struct
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).parent))
import u7shapes


def unpack(b, want):
    out, i = bytearray(), 0
    while len(out) < want:
        n = b[i]
        i += 1
        if n < 128:
            out += b[i:i + n + 1]
            i += n + 1
        else:
            out += bytes([b[i]]) * (257 - n)
            i += 1
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("flx", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--limit", type=int, default=40)
    a = ap.parse_args()
    recs = u7shapes.read_flex(a.flx)
    pal = [tuple(recs[0][i * 4:i * 4 + 4]) for i in range(256)]
    rows = []
    for line in recs[1].decode().splitlines():
        m = re.match(r"(\w+) (\d+) (\d+) (\d+) (\d+)$", line)
        if m and int(m.group(4)) == a.scale:
            rows.append((m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(5))))
    rows = rows[:a.limit]
    cell = 0
    sprites = []
    for src, sh, fr, rec in rows:
        w, h, hx, hy = struct.unpack_from("<HHhh", recs[rec], 0)
        px = unpack(recs[rec][8:], w * h)
        im = Image.new("RGBA", (w, h))
        im.putdata([(0, 0, 0, 0) if p == 255 else pal[p] for p in px])
        sprites.append((f"{src} {sh}/{fr}", im))
        cell = max(cell, w, h)
    cols = 6
    cell += 8
    sheet = Image.new("RGBA", (cols * cell, ((len(sprites) + cols - 1) // cols) * cell), (40, 40, 60, 255))
    for n, (name, im) in enumerate(sprites):
        sheet.alpha_composite(im, ((n % cols) * cell + 4, (n // cols) * cell + 4))
    sheet.convert("RGB").save(a.out)


if __name__ == "__main__":
    main()
