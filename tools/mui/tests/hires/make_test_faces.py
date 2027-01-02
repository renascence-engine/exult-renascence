#!/usr/bin/env python3
"""Write a small hi-res face set (the format in docs/hires_conversation_portraits.md) for the headless tests.

    make_test_faces.py OUT.flx SHAPE:FRAME:SCALE ...      a synthetic face for each; a damaged one with SHAPE:FRAME:SCALE:bad
    make_test_faces.py OUT.flx --bodies SHAPE:FRAME:SCALE ...   full bodies (docs/full_body_portraits.md): `bodies` rows on the
        52x78 game-pixel canvas (208x312 at scale 4), a standing figure with its feet on the bottom line; :bad truncates one
    make_test_faces.py OUT.flx --from-image SHAPE:FRAME:SCALE:GAME_W:GAME_H:IMAGE ...   a real picture (needs Pillow)

Each sprite has its own palette (bit 15 of the width). The synthetic face is GAME_W x GAME_H game pixels
times SCALE (default 56x62, the size of a retail face), a head-and-shoulders oval on a transparent
background, with a diagonal colour wash so a resize or a wrong palette is easy to see. It also serves as
the reference writer for the mod's packer.
"""
import struct
import sys


def packbits(data: bytes) -> bytes:
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        run = 1
        while i + run < n and run < 128 and data[i + run] == data[i]:
            run += 1
        if run >= 2:
            out += bytes([257 - run, data[i]])
            i += run
            continue
        j = i
        while j < n and j - i < 128 and (j + 1 >= n or data[j] != data[j + 1] or j + 2 >= n or data[j + 1] != data[j + 2]):
            j += 1
        j = max(j, i + 1)
        out += bytes([j - i - 1]) + data[i:j]
        i = j
    return bytes(out)


def flex(records):
    n = len(records)
    head = bytearray(0x80 + n * 8)
    struct.pack_into("<I", head, 0x50, 0xFFFF1A00)
    struct.pack_into("<I", head, 0x54, n)
    struct.pack_into("<I", head, 0x58, 0xCC)
    pos = len(head)
    for i, r in enumerate(records):
        struct.pack_into("<II", head, 0x80 + i * 8, pos, len(r))
        pos += len(r)
    return bytes(head) + b"".join(records)


def sprite_record(w, h, pal, idx):
    """pal: list of (r, g, b, a) up to 254; idx: w*h bytes (255 = transparent)."""
    body = struct.pack("<HHhh", w | 0x8000, h, 0, 0) + bytes([len(pal)])
    for r, g, b, a in pal:
        body += bytes([r, g, b, a])
    return body + packbits(bytes(idx))


def synthetic(w, h, seed):
    pal = [(min(255, 40 + i * 3 + seed * 40 % 90), max(0, 220 - i * 3), (i * 7 + seed * 60) % 256, 255) for i in range(64)]
    idx = bytearray([255]) * (w * h)
    cx, cy = w / 2, h * 0.42
    for y in range(h):
        for x in range(w):
            ex = ((x - cx) / (w * 0.40)) ** 2 + ((y - cy) / (h * 0.40)) ** 2
            sh = y > h * 0.80 and abs(x - cx) < w * 0.46
            if ex <= 1.0 or sh:
                idx[y * w + x] = min(63, (x + y) * 64 // (w + h))
    return pal, idx


def synthetic_body(w, h, seed):
    """A standing figure on a w x h transparent canvas: head, body and legs, feet on the bottom line."""
    pal = [(min(255, 40 + i * 3 + seed * 40 % 90), max(0, 220 - i * 3), (i * 7 + seed * 60) % 256, 255) for i in range(64)]
    idx = bytearray([255]) * (w * h)
    cx = w / 2
    for y in range(h):
        for x in range(w):
            head = ((x - cx) / (w * 0.12)) ** 2 + ((y - h * 0.12) / (h * 0.08)) ** 2 <= 1.0
            torso = h * 0.22 <= y < h * 0.60 and abs(x - cx) < w * 0.22
            legs = h * 0.60 <= y < h * 0.99 and abs(abs(x - cx) - w * 0.10) < w * 0.08
            if head or torso or legs:
                idx[y * w + x] = min(63, (x + y) * 64 // (w + h))
    return pal, idx
def from_image(path, w, h):
    """The picture scaled to h pixels tall (its own proportions, at most w wide); returns (pal, idx, width)."""
    from PIL import Image
    raw = Image.open(path)
    src = raw.convert("RGBA")
    if "A" not in raw.getbands():
        # A picture without an alpha channel (a jpeg): keep the oval, as the game's own faces are ovals.
        from PIL import ImageDraw
        mask = Image.new("L", src.size, 0)
        ImageDraw.Draw(mask).ellipse((0, 0, src.width - 1, src.height - 1), fill=255)
        src.putalpha(mask)
    w = min(w, max(1, round(src.width * h / src.height)))
    im = src.resize((w, h), Image.LANCZOS)
    q = im.convert("RGB").quantize(colors=250, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    raw = q.getpalette()[:750]
    pal = [(raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2], 255) for i in range(len(raw) // 3)]
    alpha = im.getchannel("A").tobytes()
    px = q.tobytes()
    idx = bytearray(255 if alpha[i] < 128 else min(px[i], len(pal) - 1) for i in range(w * h))
    return pal, idx, w


def main(argv):
    out, specs = argv[1], argv[2:]
    img_mode = bool(specs) and specs[0] == "--from-image"
    body_mode = bool(specs) and specs[0] == "--bodies"
    if img_mode or body_mode:
        specs = specs[1:]
    recs = [bytes(1024), b""]
    rows = []
    for k, spec in enumerate(specs):
        f = spec.split(":")
        shape, frame, scale = int(f[0]), int(f[1]), int(f[2])
        if body_mode:
            pal, idx = synthetic_body(52 * scale, 78 * scale, k)
            rec = sprite_record(52 * scale, 78 * scale, pal, idx)
            if len(f) > 3 and f[3] == "bad":
                rec = rec[:14]
        elif img_mode:
            gw, gh, path = int(f[3]), int(f[4]), f[5]
            pal, idx, sw = from_image(path, gw * scale, gh * scale)
            rec = sprite_record(sw, gh * scale, pal, idx)
        else:
            gw, gh = 56, 62
            pal, idx = synthetic(gw * scale, gh * scale, k)
            rec = sprite_record(gw * scale, gh * scale, pal, idx)
            if len(f) > 3 and f[3] == "bad":
                rec = rec[:14]    # truncated: the row loads, the record is refused
        rows.append(f"{'bodies' if body_mode else 'faces'} {shape} {frame} {scale} {len(recs)}")
        recs.append(rec)
    recs[1] = (("# test bodies\n" if body_mode else "# test faces\n") + "\n".join(rows) + "\n").encode()
    with open(out, "wb") as fh:
        fh.write(flex(recs))
    print(f"wrote {out}: {len(rows)} {'bodies' if body_mode else 'faces'}")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main(sys.argv)
