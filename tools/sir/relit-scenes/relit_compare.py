#!/usr/bin/env python3
"""relit_compare.py: three-layer comparator for Britannia Relit capture dumps.

Part of the Relit verification harness (.agents/tasks/relit/full-analysis.md section 6.3).
Standard library only (the PC's MSYS2 Python has no numpy).

A run folder holds one `dump <dir>` output: manifest.txt, *.bin (raw planes, targets, uniform blocks) and final.png.
Two trees of run folders (reference R and test O) are matched by folder name and compared layer by layer:

  L1 inputs       images, planes and maps byte-exact; the 4 uniform blocks as float32, 1e-6 relative,
                  clock-set fields masked.
  L2 pass targets RGBA8 targets: >= 99.9% of texels within 2 levels and max error <= 8.
                  Float (half) targets: relative error <= 1e-3.
  L3 final frame  mean absolute error <= 0.5 per channel, >= 99% of pixels within 4 levels, SSIM >= 0.99.

The pass threshold for a scene is the larger of the figure above and 3 x the measured R-against-R error
(`--write-noise` measures it, `--thresholds` reads it). A layer fails if any item in it fails; the first
failing layer is reported, and a frame that passes L3 but fails L1 or L2 is a failure (it matches by luck).

Usage:
  relit_compare.py --ref DIR_R --test DIR_O [--thresholds thresholds.json] [--out report.md] [--phase 1]
                   [--scene SUBSTRING ...]
  relit_compare.py --ref DIR_R1 --test DIR_R2 --write-noise noise.json     (noise floor: R against R)
DIR_R / DIR_O hold run folders `<scene>__<HHMM>__<W>x<H>/` each with a `dump/` folder (or the dump files directly).
Exit code 0 if every compared run passes, 1 if any fails, 2 on bad input.
"""
import argparse
import array
import json
import math
import struct
import sys
import zlib
from pathlib import Path

LAYERS = ("L1", "L2", "L3")

# Spec figures (full-analysis.md 6.3). Every metric is "lower is better": a fraction outside, an error, a deficit.
DEFAULT_LIMITS = {
    "diff_bytes": 0,  # L1 images and planes: byte-exact
    "uniform_rel": 1e-6,  # L1 uniform blocks
    "outside2": 0.001,  # L2 RGBA8: at most 0.1% of texels more than 2 levels off
    "max_err": 8,  # L2 RGBA8: largest single-channel error
    "float_rel": 1e-3,  # L2 float targets
    "mae": 0.5,  # L3 mean absolute error per channel
    "outside4": 0.01,  # L3 at most 1% of pixels more than 4 levels off
    "ssim_deficit": 0.01,  # L3 1 - SSIM
}
DEFAULT_CONFIG = {
    "noise_multiplier": 3.0,
    "limits": DEFAULT_LIMITS,
    "float_floor": 1e-4,  # denominator floor for relative float error (values near zero)
    "level_tol_l2": 2,
    "level_tol_l3": 4,
    # uniform block -> float indices set from the clock by the shim (tex_size[2] is float 2 of block 0)
    "uniform_mask": {"0": [2]},
    # Runs (folder-name substrings) whose non-party actors are masked (Kiro, 15 Dec: the walking scene's town NPCs step
    # at other times in a different game build; see the README). Empty: nothing masked.
    "actor_mask": {"runs": [], "margin": 8, "shadow_margin": 0},
    "noise": {},
    # L2 targets not compared: the pass that writes them is left out of the frame (skippass), so they hold whatever
    # was there before.  Empty: every target compared.
    "skip_targets": [],
}
# Walkers (people, as capsules) in uniform block 2 (frame.glsl std140 layout, lightrender.cc Frame_uniforms):
# after 24 x 2 vec4 of leaves, 24 x 2 vec4 per walker: x, y (render-target pixels), z, radius; vx, vy, ground, height.
WALKER_FLOAT0, WALKER_SLOTS = 192, 24
WALKER_COUNT_BLOCK0 = 62  # counts[2] in block 0

# Layer membership by manifest name.
L1_EXACT = (
    "index", "surface_plane", "normal_plane", "ceiling_plane", "fx_layer", "glass_layer",
    "palette_albedo", "palette_live", "roof_map", "terrain_map", "leaf_map", "print_map", "river_map",
    # (v0.2.1 shim: the trees drawn apart, and the new maps.  Absent from both in older dumps, so skipped there.)
    "tree_front", "tree_sheet_index", "tree_sheet_surface", "tree_sheet_normal", "tree_sprites", "woodland", "desert_map",
)
L1_UNIFORMS = ("uniform_block0", "uniform_block1", "uniform_block2", "uniform_block3")
# Pass targets L2 (all that `dump` can write; a target absent from both runs is skipped).
L2_TARGETS = (
    "occlusion0", "occlusion1", "occlusion2", "occlusion3", "blur0", "blur1", "blur2", "blur3",
    "ao", "ao_blur", "mask", "shore", "glow", "bloom0", "bloom1", "bloom2", "bloom3", "lit", "wet", "air",
    "scene0", "scene1", "scene2", "depth",  # (v0.2.1: the scene with the trees in, and the depth pass.)
)


class CompareError(Exception):
    pass


# ---------------------------------------------------------------- manifest and files

def find_dump_dir(run: Path) -> Path:
    if (run / "manifest.txt").is_file():
        return run
    if (run / "dump" / "manifest.txt").is_file():
        return run / "dump"
    raise CompareError(f"no manifest.txt in {run}")


def read_manifest(dump: Path) -> dict:
    """name -> dict(file, bytes, w, h, fmt, hash). Header lines start with '#' or are clock_ms/seed."""
    items = {}
    meta = {}
    for line in (dump / "manifest.txt").read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) == 2:
            meta[parts[0]] = parts[1]
            continue
        if len(parts) < 7:
            raise CompareError(f"bad manifest line in {dump}: {line!r}")
        name, fname, nbytes, w, h, fmt, h64 = parts[:7]
        items[name] = {"file": fname, "bytes": int(nbytes), "w": int(w), "h": int(h), "fmt": fmt, "hash": h64}
    return {"items": items, "meta": meta}


def channels_of(fmt: str) -> int:
    f = fmt.upper()
    if f.startswith("RGBA") or "ABGR8888" in f or "RGBA8888" in f:
        return 4
    if f.startswith("RGB"):
        return 3
    return 1


def is_float_fmt(fmt: str) -> bool:
    return "FLOAT" in fmt.upper() or fmt.upper() in ("RGBA16F", "RGBA32F")


# ---------------------------------------------------------------- PNG (8-bit, non-interlaced; enough for dump final.png)

def read_png(path: Path):
    """Returns (width, height, channels, bytes) with rows packed tight."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise CompareError(f"{path} is not a PNG")
    pos = 8
    idat = []
    ihdr = None
    palette = None
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if typ == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"PLTE":
            palette = body
        elif typ == b"IDAT":
            idat.append(body)
        elif typ == b"IEND":
            break
    if ihdr is None:
        raise CompareError(f"{path}: no IHDR")
    w, h, depth, ctype, _, _, interlace = ihdr
    if depth != 8 or interlace != 0 or ctype not in (0, 2, 3, 6):
        raise CompareError(f"{path}: unsupported PNG (depth {depth}, type {ctype}, interlace {interlace})")
    ch = {0: 1, 2: 3, 3: 1, 6: 4}[ctype]
    raw = zlib.decompress(b"".join(idat))
    stride = w * ch
    out = bytearray(stride * h)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        ft = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if ft == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 255
        elif ft == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif ft == 3:
            for i in range(stride):
                left = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b = prev[i]
                c = prev[i - ch] if i >= ch else 0
                pa = abs(b - c)
                pb = abs(a - c)
                pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        elif ft != 0:
            raise CompareError(f"{path}: bad PNG filter {ft}")
        out[y * stride:(y + 1) * stride] = line
        prev = line
    if ctype == 3:  # expand palette to RGB
        if palette is None:
            raise CompareError(f"{path}: palette PNG without PLTE")
        rgb = bytearray()
        for idx in out:
            rgb += palette[idx * 3:idx * 3 + 3]
        return w, h, 3, bytes(rgb)
    return w, h, ch, bytes(out)


def write_png(path: Path, w: int, h: int, channels: int, pixels: bytes) -> None:
    """Minimal PNG writer (filter 0). Used by tests."""
    ctype = {1: 0, 3: 2, 4: 6}[channels]

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)

    stride = w * channels
    raw = b"".join(b"\x00" + pixels[y * stride:(y + 1) * stride] for y in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ctype, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


# ---------------------------------------------------------------- metrics

def metric_exact(a: bytes, b: bytes) -> dict:
    if a == b:
        return {"diff_bytes": 0}
    n = abs(len(a) - len(b))
    n += sum(1 for x, y in zip(a, b) if x != y)
    return {"diff_bytes": n}


def metric_uniform(a: bytes, b: bytes, mask: set, rel_floor: float = 1e-30) -> dict:
    if len(a) != len(b):
        return {"uniform_rel": math.inf}
    n = len(a) // 4
    fa = struct.unpack(f"<{n}f", a[:n * 4])
    fb = struct.unpack(f"<{n}f", b[:n * 4])
    worst = 0.0
    for i, (x, y) in enumerate(zip(fa, fb)):
        if i in mask or x == y:
            continue
        if math.isnan(x) or math.isnan(y):
            worst = math.inf
            break
        d = abs(x - y) / max(abs(x), abs(y), rel_floor)
        if d > worst:
            worst = d
    return {"uniform_rel": worst}


def metric_rgba8(a: bytes, b: bytes, ch: int, tol: int) -> dict:
    if len(a) != len(b):
        return {"outside2": 1.0, "max_err": 255}
    if a == b:
        return {"outside2": 0.0, "max_err": 0}
    d = [abs(x - y) for x, y in zip(a, b)]
    mx = max(d)
    if ch == 1:
        texel = d
    elif ch == 3:
        texel = list(map(max, d[0::3], d[1::3], d[2::3]))
    else:
        texel = list(map(max, d[0::4], d[1::4], d[2::4], d[3::4]))
    outside = sum(1 for v in texel if v > tol)
    return {"outside2": outside / len(texel), "max_err": mx}


def metric_float16(a: bytes, b: bytes, floor: float) -> dict:
    if len(a) != len(b) or len(a) % 2:
        return {"float_rel": math.inf}
    if a == b:
        return {"float_rel": 0.0}
    ha = array.array("H")
    hb = array.array("H")
    ha.frombytes(a)
    hb.frombytes(b)
    if sys.byteorder == "big":
        ha.byteswap()
        hb.byteswap()
    worst = 0.0
    for i, (x, y) in enumerate(zip(ha, hb)):
        if x == y:
            continue
        fx = struct.unpack("<e", struct.pack("<H", x))[0]
        fy = struct.unpack("<e", struct.pack("<H", y))[0]
        if math.isnan(fx) or math.isnan(fy) or math.isinf(fx) or math.isinf(fy):
            return {"float_rel": math.inf}
        r = abs(fx - fy) / max(abs(fx), abs(fy), floor)
        if r > worst:
            worst = r
    return {"float_rel": worst}


def luma(pix: bytes, ch: int) -> list:
    if ch == 1:
        return list(pix)
    r = pix[0::ch]
    g = pix[1::ch]
    b = pix[2::ch]
    return [(299 * x + 587 * y + 114 * z) / 1000.0 for x, y, z in zip(r, g, b)]


def ssim_blocks(la: list, lb: list, w: int, h: int, bs: int = 8) -> float:
    """Mean SSIM over non-overlapping bs x bs blocks of luma (standard constants, L = 255)."""
    c1 = (0.01 * 255) ** 2
    c2 = (0.03 * 255) ** 2
    total = 0.0
    count = 0
    n = bs * bs
    for by in range(0, h - bs + 1, bs):
        for bx in range(0, w - bs + 1, bs):
            sa = sb = saa = sbb = sab = 0.0
            for y in range(by, by + bs):
                o = y * w + bx
                ra = la[o:o + bs]
                rb = lb[o:o + bs]
                sa += sum(ra)
                sb += sum(rb)
                saa += sum(x * x for x in ra)
                sbb += sum(x * x for x in rb)
                sab += sum(x * y for x, y in zip(ra, rb))
            ma = sa / n
            mb = sb / n
            va = saa / n - ma * ma
            vb = sbb / n - mb * mb
            cov = sab / n - ma * mb
            total += ((2 * ma * mb + c1) * (2 * cov + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2))
            count += 1
    return total / count if count else 1.0


def metric_final(pa: Path, pb: Path, tol: int, mask=None) -> dict:
    """mask(w, h): rects in the PNG's pixels where the test is taken as the reference's (the actor mask), or None."""
    wa, ha, ca, a = read_png(pa)
    wb, hb, cb, b = read_png(pb)
    if mask and (wa, ha, ca) == (wb, hb, cb):
        rects = mask(wa, ha)
        if rects:
            b, _ = apply_mask(a, b, wa, ha, rects)
    if (wa, ha, ca) != (wb, hb, cb):
        return {"mae": math.inf, "outside4": 1.0, "ssim_deficit": 1.0}
    if a == b:
        return {"mae": 0.0, "outside4": 0.0, "ssim_deficit": 0.0}
    d = [abs(x - y) for x, y in zip(a, b)]
    mae = sum(d) / len(d)
    if ca == 1:
        texel = d
    else:
        texel = list(map(max, *[d[i::ca] for i in range(ca)]))
    outside = sum(1 for v in texel if v > tol) / len(texel)
    s = ssim_blocks(luma(a, ca), luma(b, ca), wa, ha)
    return {"mae": mae, "outside4": outside, "ssim_deficit": max(0.0, 1.0 - s)}


# ---------------------------------------------------------------- thresholds

def load_config(path) -> dict:
    cfg = json.loads(json.dumps(DEFAULT_CONFIG))
    if path:
        user = json.loads(Path(path).read_text())
        for k, v in user.items():
            if k == "limits":
                cfg["limits"].update(v)
            elif k == "uniform_mask":
                cfg["uniform_mask"].update(v)
            elif k == "actor_mask":
                cfg["actor_mask"].update(v)
            else:
                cfg[k] = v
    return cfg


def threshold_for(cfg: dict, run: str, item: str, metric: str) -> float:
    """max(spec figure, multiplier x measured R-against-R error for this run, item and metric)."""
    limit = cfg["limits"][metric]
    noise = cfg["noise"]
    entry = noise.get(run, noise.get("*", {})).get(item, {})
    return max(limit, cfg["noise_multiplier"] * entry.get(metric, 0))


# ---------------------------------------------------------------- compare one run

def walkers_of(block2: bytes) -> list:
    n = len(block2) // 4
    f = struct.unpack(f"<{n}f", block2[:n * 4])
    out = []
    for i in range(WALKER_SLOTS):
        w = tuple(f[WALKER_FLOAT0 + 8 * i:WALKER_FLOAT0 + 8 * i + 8])
        if len(w) == 8 and any(w):
            out.append(w)
    return out


def actor_mask_rects(wr: list, wt: list, margin: int) -> list:
    """Rectangles (x0, y0, x1, y1, inclusive, render-target pixels) round every walker present in only one run.
    The party (the Avatar and companions) steps the same in both builds, so its walkers match and stay unmasked.
    A walker is drawn up and left of its foot point by its height (the sprite above the feet), as gamerend paints it."""
    only_r = list(wr)
    only_t = []
    for w in wt:
        if w in only_r:
            only_r.remove(w)
        else:
            only_t.append(w)
    rects = []
    for x, y, z, r, vx, vy, ground, h in only_r + only_t:
        rects.append((int(math.floor(x - h - r - margin)), int(math.floor(y - h - r - margin)),
                      int(math.ceil(x + r + margin)), int(math.ceil(y + r + margin))))
    return rects


ROOF_MAP_MARGIN = 24  # (Tiles round the view: lightrender/relit_frame roof map origin = scroll - 24.)


def tile_rects(rects: list, index_w: int, index_h: int, view_w: int, view_h: int) -> list:
    """The pixel rects as roof/leaf map cells (8-pixel tiles; the G-buffer's margin taken off; one tile more round)."""
    mx, my = (index_w - view_w) // 2, (index_h - view_h) // 2
    return [((x0 - mx) // 8 + ROOF_MAP_MARGIN - 1, (y0 - my) // 8 + ROOF_MAP_MARGIN - 1,
             (x1 - mx) // 8 + ROOF_MAP_MARGIN + 1, (y1 - my) // 8 + ROOF_MAP_MARGIN + 1) for x0, y0, x1, y1 in rects]


def rects_for(rects: list, tw: int, th: int, index_w: int, index_h: int, view) -> list:
    """The index-space rects in a target's space: the same size, a fraction of it (bloom, glow), or the window's
    (lit, wet, air: the view fitted and centred in it, without the G-buffer's margin). None if it can't be mapped."""
    if (tw, th) == (index_w, index_h):
        return rects
    for k in (2, 4, 8, 16):
        if (tw, th) == (index_w // k, index_h // k):
            return [(x0 // k - 1, y0 // k - 1, x1 // k + 1, y1 // k + 1) for x0, y0, x1, y1 in rects]
    if not view:
        return None
    vw, vh = view
    mx, my = (index_w - vw) // 2, (index_h - vh) // 2
    sc = min(tw / vw, th / vh)
    ox, oy = (tw - vw * sc) / 2, (th - vh * sc) / 2
    return [(int((x0 - mx) * sc + ox) - 1, int((y0 - my) * sc + oy) - 1, int((x1 - mx) * sc + ox) + 1,
             int((y1 - my) * sc + oy) + 1) for x0, y0, x1, y1 in rects]


def grow(rects: list, m: int) -> list:
    return [(x0 - m, y0 - m, x1 + m, y1 + m) for x0, y0, x1, y1 in rects]


def apply_mask(a: bytes, b: bytes, w: int, h: int, rects: list):
    """b with the masked pixels copied from a (same size, w x h pixels of len/(w*h) bytes); and how many pixels."""
    if not rects or w <= 0 or h <= 0 or len(a) != len(b) or len(a) % (w * h):
        return b, 0
    bpp = len(a) // (w * h)
    out = bytearray(b)
    seen = set()
    for x0, y0, x1, y1 in rects:
        lo, hi = max(0, x0), min(w - 1, x1)
        if lo > hi:
            continue
        for y in range(max(0, y0), min(h - 1, y1) + 1):
            o0, o1 = (y * w + lo) * bpp, (y * w + hi + 1) * bpp
            out[o0:o1] = a[o0:o1]
            seen.update(range(y * w + lo, y * w + hi + 1))
    return bytes(out), len(seen)


def diff_clusters(a: bytes, b: bytes, w: int, gap: int = 3) -> list:
    """Clusters of differing pixels of two single-byte planes: (count, x0, x1, y0, y1), largest first."""
    pts = {(i % w, i // w) for i, (x, y) in enumerate(zip(a, b)) if x != y}
    seen, out = set(), []
    for p in pts:
        if p in seen:
            continue
        stack, xs, ys = [p], [], []
        seen.add(p)
        while stack:
            x, y = stack.pop()
            xs.append(x)
            ys.append(y)
            for dx in range(-gap, gap + 1):
                for dy in range(-gap, gap + 1):
                    q = (x + dx, y + dy)
                    if q in pts and q not in seen:
                        seen.add(q)
                        stack.append(q)
        out.append((len(xs), min(xs), max(xs), min(ys), max(ys)))
    return sorted(out, reverse=True)


def write_crops(path: Path, a: bytes, b: bytes, w: int, pal: bytes, clusters: list, pad: int = 24) -> None:
    """A PNG of the largest differing clusters: per cluster, the reference beside the test, as the palette shows them."""
    tiles = []
    for c in clusters[:6]:
        x0, x1, y0, y1 = max(0, c[1] - pad), c[2] + pad, max(0, c[3] - pad), c[4] + pad
        tw, th = x1 - x0 + 1, y1 - y0 + 1
        rows = []
        for y in range(y0, y0 + th):
            row = bytearray()
            for src in (a, b):
                for x in range(x0, x0 + tw):
                    i = y * w + x
                    v = src[i] if 0 <= x < w and i < len(src) else 0
                    row += pal[3 * v:3 * v + 3]
                row += b"\xff\x00\xff" * 2
            rows.append(bytes(row))
        tiles.append((2 * tw + 4, rows))
    if not tiles:
        return
    width = max(t[0] for t in tiles)
    out = bytearray()
    for tw, rows in tiles:
        for r in rows:
            out += r + b"\x00\x00\x00" * (width - tw)
        out += b"\xff\xff\xff" * width * 2
    height = len(out) // (3 * width)
    write_png(path, width, height, 3, bytes(out))


def explain_run(ref: Path, test: Path, cfg: dict, crop_dir=None) -> str:
    """For --explain: the walkers of both runs, the mask, and where the index plane still differs after it."""
    dr, dt = find_dump_dir(ref), find_dump_dir(test)
    mr, mt = read_manifest(dr), read_manifest(dt)
    lines = [f"### {ref.name}"]
    ia, ib = mr["items"].get("index"), mt["items"].get("index")
    ua, ub = mr["items"].get("uniform_block2"), mt["items"].get("uniform_block2")
    if not (ia and ib and ua and ub):
        return "\n".join(lines + ["(no index or uniform_block2)"])
    wr, wt = walkers_of((dr / ua["file"]).read_bytes()), walkers_of((dt / ub["file"]).read_bytes())
    for tag, ws in (("ref", wr), ("test", wt)):
        lines.append(f"{tag} walkers: " + "; ".join(f"{w[0]:g},{w[1]:g} r{w[3]:g} h{w[7]:g}" for w in ws))
    rects = actor_mask_rects(wr, wt, int(cfg.get("actor_mask", {}).get("margin", 8)))
    lines.append("mask: " + "; ".join(f"x {r[0]}-{r[2]} y {r[1]}-{r[3]}" for r in rects))
    a, b = (dr / ia["file"]).read_bytes(), (dt / ib["file"]).read_bytes()
    b, _ = apply_mask(a, b, ia["w"], ia["h"], rects)
    for name in L1_EXACT:  # (The other planes and maps: where they differ, texel and channel.)
        x, y = mr["items"].get(name), mt["items"].get(name)
        if name == "index" or not x or not y or x["hash"] == y["hash"] or not x["w"] or not x["h"]:
            continue
        ra, rb = (dr / x["file"]).read_bytes(), (dt / y["file"]).read_bytes()
        bpp = max(1, len(ra) // (x["w"] * x["h"]))
        if (x["w"], x["h"]) == (ia["w"], ia["h"]):
            rb, _ = apply_mask(ra, rb, x["w"], x["h"], rects)
        elif name in ("roof_map", "leaf_map") and "__" in ref.name:
            vw, vh = [int(v) for v in ref.name.rsplit("__", 1)[-1].split("x")]
            rb, _ = apply_mask(ra, rb, x["w"], x["h"], tile_rects(rects, ia["w"], ia["h"], vw, vh))
        offs = [i for i, (p, q) in enumerate(zip(ra, rb)) if p != q]
        if offs:
            lines.append(f"{name} ({x['w']}x{x['h']}, {bpp} B/texel) differs at {len(offs)} bytes: " + "; ".join(
                f"x {(i // bpp) % x['w']} y {(i // bpp) // x['w']} ch {i % bpp} {ra[i]}->{rb[i]}" for i in offs[:12]))
    clusters = diff_clusters(a, b, ia["w"])
    for c in clusters[:12]:
        lines.append(f"index still differs: {c[0]} px at x {c[1]}-{c[2]} y {c[3]}-{c[4]}")
    pal = mr["items"].get("palette_live")
    if crop_dir and pal and clusters:
        crop_dir.mkdir(parents=True, exist_ok=True)
        write_crops(crop_dir / f"{ref.name}.png", a, b, ia["w"], (dr / pal["file"]).read_bytes(), clusters)
        lines.append(f"crops: {crop_dir / (ref.name + '.png')} (reference left, test right; largest clusters first)")
    return "\n".join(lines)


def measure_run(ref: Path, test: Path, cfg: dict) -> dict:
    """Returns {layer: {item: {"status": ..., "metrics": {...}} }}; status is measured / missing-one / absent."""
    dr, dt = find_dump_dir(ref), find_dump_dir(test)
    mr, mt = read_manifest(dr), read_manifest(dt)
    out = {layer: {} for layer in LAYERS}

    def pair(name):
        a, b = mr["items"].get(name), mt["items"].get(name)
        if a is None and b is None:
            return None, None, "absent"
        if a is None or b is None:
            return a, b, "missing-" + ("ref" if a is None else "test")
        return a, b, "ok"

    def raw(d, it):
        return (d / it["file"]).read_bytes()

    am = cfg.get("actor_mask", {})
    rects, mask_dims = [], None
    if any(sub in ref.name for sub in am.get("runs", [])):
        a, b, st = pair("uniform_block2")
        ia = mr["items"].get("index")
        if st == "ok" and ia:
            rects = actor_mask_rects(walkers_of(raw(dr, a)), walkers_of(raw(dt, b)), int(am.get("margin", 8)))
            mask_dims = (ia["w"], ia["h"])
    out["masked"] = {"rects": len(rects), "pixels": 0}
    view = [int(v) for v in ref.name.rsplit("__", 1)[-1].split("x")] if "__" in ref.name else None
    shadow_rects = grow(rects, int(am.get("shadow_margin", 0)))

    def masked(a, b, da, db):
        """Bytes of both items, the test's masked with the reference's where non-party actors are."""
        x, y = raw(dr, da), raw(dt, db)
        is_pass = da["file"].rsplit(".", 1)[0] in L2_TARGETS
        if rects and da["w"] and da["h"] and ((da["w"], da["h"]) == mask_dims or is_pass):
            use = rects_for(shadow_rects if is_pass else rects, da["w"], da["h"], mask_dims[0], mask_dims[1], view)
            if use is not None:  # (Pass targets: the NPCs' shadows too.)
                y, n = apply_mask(x, y, da["w"], da["h"], use)
                out["masked"]["pixels"] = max(out["masked"]["pixels"], n)
        elif rects and view and da["file"].startswith(("roof_map", "leaf_map")):
            y, _ = apply_mask(x, y, da["w"], da["h"], tile_rects(rects, mask_dims[0], mask_dims[1], view[0], view[1]))
        return x, y

    for name in L1_EXACT:
        a, b, st = pair(name)
        if st == "absent":
            continue
        if st != "ok":
            out["L1"][name] = {"status": st, "metrics": {}}
        elif a["hash"] == b["hash"] and a["bytes"] == b["bytes"]:
            out["L1"][name] = {"status": "ok", "metrics": {"diff_bytes": 0}}
        else:
            out["L1"][name] = {"status": "ok", "metrics": metric_exact(*masked(a, b, a, b))}
    for i, name in enumerate(L1_UNIFORMS):
        a, b, st = pair(name)
        if st == "absent":
            continue
        if st != "ok":
            out["L1"][name] = {"status": st, "metrics": {}}
        else:
            mask = set(cfg["uniform_mask"].get(str(i), []))
            if rects and i == 2:  # (The walkers: compared one by one above, for the mask.)
                mask |= set(range(WALKER_FLOAT0, WALKER_FLOAT0 + 8 * WALKER_SLOTS))
            if rects and i == 0:
                mask.add(WALKER_COUNT_BLOCK0)
            out["L1"][name] = {"status": "ok", "metrics": metric_uniform(raw(dr, a), raw(dt, b), mask)}
    for name in L2_TARGETS:
        if name in cfg.get("skip_targets", []):
            continue
        a, b, st = pair(name)
        if st == "absent":
            continue
        if st != "ok":
            out["L2"][name] = {"status": st, "metrics": {}}
            continue
        if a["hash"] == b["hash"] and a["bytes"] == b["bytes"]:
            m = {"float_rel": 0.0} if is_float_fmt(a["fmt"]) else {"outside2": 0.0, "max_err": 0}
        elif is_float_fmt(a["fmt"]):
            m = metric_float16(*masked(a, b, a, b), cfg["float_floor"])
        else:
            m = metric_rgba8(*masked(a, b, a, b), channels_of(a["fmt"]), cfg["level_tol_l2"])
        out["L2"][name] = {"status": "ok", "metrics": m}
    a, b, st = pair("final")
    if st != "absent":
        if st != "ok":
            out["L3"]["final"] = {"status": st, "metrics": {}}
        elif a["hash"] == b["hash"]:
            out["L3"]["final"] = {"status": "ok", "metrics": {"mae": 0.0, "outside4": 0.0, "ssim_deficit": 0.0}}
        else:
            l3mask = None
            if rects and am.get("l3"):  # (The final frame, window-sized, masked like the pass targets.)
                def l3mask(w, h):
                    return rects_for(shadow_rects, w, h, mask_dims[0], mask_dims[1], view)
            out["L3"]["final"] = {"status": "ok",
                                  "metrics": metric_final(dr / a["file"], dt / b["file"], cfg["level_tol_l3"], l3mask)}
    return out


def judge(run: str, measured: dict, cfg: dict) -> dict:
    """Adds pass/fail per item and layer. Returns {"layers": {L: "pass"|"fail"|"none"}, "first_fail": L|None, "fails": [...]}"""
    layers = {}
    fails = []
    for layer in LAYERS:
        items = measured[layer]
        if not items:
            layers[layer] = "none"  # nothing to compare: an empty layer is a failure for L1 and L3, see below
            continue
        ok = True
        for item, rec in items.items():
            if rec["status"] != "ok":
                ok = False
                fails.append((layer, item, rec["status"], None, None))
                continue
            for metric, value in rec["metrics"].items():
                thr = threshold_for(cfg, run, item, metric)
                rec.setdefault("thr", {})[metric] = thr
                if not (value <= thr):  # NaN fails too
                    ok = False
                    fails.append((layer, item, metric, value, thr))
        layers[layer] = "pass" if ok else "fail"
    # L1 and L3 must exist in every real run; a missing layer there is not a pass.
    for layer in ("L1", "L3"):
        if layers[layer] == "none":
            layers[layer] = "fail"
            fails.append((layer, "(layer)", "no data in either run", None, None))
    first = next((layer for layer in LAYERS if layers[layer] == "fail"), None)
    return {"layers": layers, "first_fail": first, "fails": fails}


def scene_runs(root: Path) -> dict:
    runs = {}
    if (root / "manifest.txt").is_file() or (root / "dump" / "manifest.txt").is_file():
        runs[root.name] = root
        return runs
    for p in sorted(root.iterdir()):
        if p.is_dir() and ((p / "manifest.txt").is_file() or (p / "dump" / "manifest.txt").is_file()):
            runs[p.name] = p
    return runs


def fmt_num(v) -> str:
    if v is None:
        return "-"
    if isinstance(v, float):
        return "inf" if math.isinf(v) else f"{v:.3g}"
    return str(v)


def build_report(title: str, results: list, cfg: dict, only_missing: list) -> str:
    lines = [f"# {title}", ""]
    npass = sum(1 for r in results if r["judge"]["first_fail"] is None)
    lines.append(f"{npass} of {len(results)} runs pass. Threshold per item: the larger of the spec figure and "
                 f"{cfg['noise_multiplier']:g} x the measured reference-against-reference error.")
    lines += ["", "| Run | L1 inputs | L2 passes | L3 final | First failing layer | Worst item |", "|---|---|---|---|---|---|"]
    for r in results:
        j = r["judge"]
        worst = "-"
        if j["fails"]:
            layer, item, metric, val, thr = j["fails"][0]
            worst = f"{item} {metric}" + (f" {fmt_num(val)} > {fmt_num(thr)}" if val is not None else "")
        lines.append(f"| {r['run']} | " + " | ".join(j["layers"][L].upper() for L in LAYERS)
                     + f" | {j['first_fail'] or '-'} | {worst} |")
    masked = [r for r in results if r["measured"].get("masked", {}).get("rects")]
    if masked:
        lines += ["", "Non-party actors masked (actor_mask in the thresholds file; L1 images and L2 targets, and the "
                  "walker uniforms):", ""]
        lines += [f"- {r['run']}: {r['measured']['masked']['rects']} actors, {r['measured']['masked']['pixels']} pixels"
                  for r in masked]
    if only_missing:
        lines += ["", "Runs present in only one tree (counted as failures):", ""]
        lines += [f"- {m}" for m in only_missing]
    fail_runs = [r for r in results if r["judge"]["fails"]]
    if fail_runs:
        lines += ["", "## Failing items", "", "| Run | Layer | Item | Metric | Measured | Threshold |", "|---|---|---|---|---|---|"]
        for r in fail_runs:
            for layer, item, metric, val, thr in r["judge"]["fails"]:
                lines.append(f"| {r['run']} | {layer} | {item} | {metric} | {fmt_num(val)} | {fmt_num(thr)} |")
    return "\n".join(lines) + "\n"


def write_noise(results: list, path: Path, base: dict) -> None:
    """Store measured R-against-R metrics per run and item as the noise floor (merged into the thresholds file)."""
    noise = base.get("noise", {})
    for r in results:
        per_item = {}
        for layer in LAYERS:
            for item, rec in r["measured"][layer].items():
                if rec["status"] == "ok":
                    per_item[item] = rec["metrics"]
        noise[r["run"]] = per_item
    out = {k: v for k, v in base.items() if k != "noise"}
    out["noise"] = noise
    path.write_text(json.dumps(out, indent=1, sort_keys=True, default=str) + "\n")


def run_compare(ref_root: Path, test_root: Path, cfg: dict, scene_filters=None):
    rr, tr = scene_runs(ref_root), scene_runs(test_root)
    if len(rr) == 1 and len(tr) == 1 and (ref_root / "manifest.txt").is_file() | (ref_root / "dump" / "manifest.txt").is_file() \
            and (test_root / "manifest.txt").is_file() | (test_root / "dump" / "manifest.txt").is_file():
        tr = {next(iter(rr)): next(iter(tr.values()))}    # two single runs given directly: compare them under one name
    names = sorted(set(rr) | set(tr))
    if scene_filters:
        names = [n for n in names if any(s in n for s in scene_filters)]
    results, only = [], []
    for n in names:
        if n not in rr or n not in tr:
            only.append(f"{n} (only in {'reference' if n in rr else 'test'})")
            continue
        measured = measure_run(rr[n], tr[n], cfg)
        results.append({"run": n, "measured": measured, "judge": judge(n, measured, cfg)})
    return results, only


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ref", required=True, type=Path)
    ap.add_argument("--test", required=True, type=Path)
    ap.add_argument("--thresholds", help="JSON: noise floor and overrides (see thresholds.example.json)")
    ap.add_argument("--out", type=Path, help="Markdown report path (default: print only)")
    ap.add_argument("--title", default="Relit parity")
    ap.add_argument("--phase", help="phase label added to the title")
    ap.add_argument("--scene", action="append", help="only runs whose folder name contains this text")
    ap.add_argument("--explain", action="store_true",
                    help="print, for each run, both runs' walkers, the actor mask and where the index still differs")
    ap.add_argument("--crops", type=Path, help="with --explain: write PNG crops of the differences here")
    ap.add_argument("--write-noise", type=Path, help="measure ref against test as the noise floor and write it here")
    args = ap.parse_args(argv)
    try:
        cfg = load_config(args.thresholds)
        if args.explain:
            rr, tr = scene_runs(args.ref), scene_runs(args.test)
            for n in sorted(set(rr) & set(tr)):
                if not args.scene or any(sub in n for sub in args.scene):
                    print(explain_run(rr[n], tr[n], cfg, args.crops))
            return 0
        results, only = run_compare(args.ref, args.test, cfg, args.scene)
    except (CompareError, OSError, ValueError) as e:
        print(f"relit_compare: {e}", file=sys.stderr)
        return 2
    if not results and not only:
        print("relit_compare: no runs found", file=sys.stderr)
        return 2
    if args.write_noise:
        write_noise(results, args.write_noise, json.loads(Path(args.thresholds).read_text()) if args.thresholds else {})
        print(f"noise floor for {len(results)} runs written to {args.write_noise}")
    title = args.title + (f", phase {args.phase}" if args.phase else "")
    report = build_report(title, results, cfg, only)
    if args.out:
        args.out.write_text(report)
    sys.stdout.write(report)
    bad = only or any(r["judge"]["first_fail"] for r in results)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
