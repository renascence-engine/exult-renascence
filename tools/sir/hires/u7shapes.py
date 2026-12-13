"""Readers for Ultima VII FLEX files, shape records and palettes (offline art tool).

Shape record layout follows shapes/vgafile.cc (Shape::load, Shape_frame::get_rle_shape) and the
span decoder in imagewin/ibuf8.cc.
"""
import struct


def read_flex(path):
    """Return the list of records of a FLEX file as bytes."""
    data = open(path, "rb").read()
    magic, count = struct.unpack_from("<II", data, 0x50)
    if magic != 0xFFFF1A00:
        raise ValueError(f"{path}: not a FLEX file")
    recs = []
    for i in range(count):
        off, size = struct.unpack_from("<II", data, 0x80 + i * 8)
        recs.append(data[off:off + size] if size else b"")
    return recs


def read_palette(path, index=0):
    """A 6-bit VGA palette record as 256 (r, g, b) bytes, scaled to 8 bits."""
    rec = read_flex(path)[index]
    return [tuple(min(255, rec[i * 3 + c] * 255 // 63) for c in range(3)) for i in range(256)]


class Frame:
    def __init__(self, xleft, xright, yabove, ybelow, pixels):
        self.xleft, self.xright, self.yabove, self.ybelow = xleft, xright, yabove, ybelow
        self.w = xleft + xright + 1
        self.h = yabove + ybelow + 1
        self.pixels = pixels  # rows of palette indices, 255 transparent


def _rle_frame(rec, off, end):
    xright, xleft, yabove, ybelow = struct.unpack_from("<hhhh", rec, off)
    w, h = xleft + xright + 1, yabove + ybelow + 1
    if w <= 0 or h <= 0 or w > 1024 or h > 1024:
        raise ValueError("bad frame extents")
    px = [[255] * w for _ in range(h)]
    p = off + 8
    while p + 2 <= end:
        scan = struct.unpack_from("<H", rec, p)[0]
        p += 2
        if scan == 0:
            break
        enc, n = scan & 1, scan >> 1
        sx, sy = struct.unpack_from("<hh", rec, p)
        p += 4
        x, y = xleft + sx, yabove + sy
        got = 0
        while got < n:
            if not enc:
                run = rec[p:p + n]
                p += n
                got = n
                vals = list(run)
            else:
                b = rec[p]
                p += 1
                cnt = b >> 1
                if b & 1:
                    vals = [rec[p]] * cnt
                    p += 1
                else:
                    vals = list(rec[p:p + cnt])
                    p += cnt
                got += cnt
            for v in vals:
                if 0 <= y < h and 0 <= x < w:
                    px[y][x] = v
                x += 1
    return Frame(xleft, xright, yabove, ybelow, px)


def read_shape(rec):
    """Frames of one shape record (RLE shapes; flat 8x8 tiles come out as 8x8 frames)."""
    if not rec:
        return []
    total = struct.unpack_from("<I", rec, 0)[0]
    if total == len(rec):
        first = struct.unpack_from("<I", rec, 4)[0]
        n = (first - 4) // 4
        offs = [struct.unpack_from("<I", rec, 4 + 4 * i)[0] for i in range(n)] + [total]
        frames = []
        for i in range(n):
            try:
                frames.append(_rle_frame(rec, offs[i], offs[i + 1]))
            except (ValueError, struct.error, IndexError):
                frames.append(None)
        return frames
    frames = []
    for i in range(len(rec) // 64):
        rows = [list(rec[i * 64 + r * 8:i * 64 + r * 8 + 8]) for r in range(8)]
        frames.append(Frame(0, 7, 0, 7, rows))
    return frames
