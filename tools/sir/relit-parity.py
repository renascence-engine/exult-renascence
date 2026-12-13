#!/usr/bin/env python3
"""Relit tier checks: the look against the approved frames, and geometry (no pixel moves).

Look (default): reads <dir>/ours-gpu-<scene>.png, ours-cpu-<scene>.png, approved/ours-gpu-<scene>.png and, when
present, theirs-<scene>.png (window screenshots of the game at 960x600, scale 1, letterboxed by the window). It
crops the black bars, resizes each to 960x600, leaves out MASKS and prints per scene:

  corr2 app  blurred luma correlation, GPU port vs the approved frame (gate >= 0.95)
  dRGB app   GPU port minus the approved frame, mean per channel (gate |d| <= 3)
  |d| app    GPU port vs the approved frame, mean absolute difference per channel (gate <= 6)
  corr cpu   luma correlation, our CPU path vs the GPU port, per pixel and blurred (for reference)
  dRGB rel   GPU port minus Britannia Relit's own frame, mean per channel (for reference only)

The approved frames are the look James approved on 12 Dec ("your GPU tier is better than relit"); their game's
frames no longer gate anything. Two runs of the same build differ by corr2 0.993-0.999 and |d| <= 1.4 (townsfolk
and speech move), so the gates leave room for that and catch a real change of look.

Geometry (--geometry DIR, and <dir>/geometry when it exists): for every <label>-unlit.png with a <label>-lit.png
beside it (the unlit frame the recorder painted and the screen in the same paint, both at the game's own pixels:
EXULT_SHADED_DUMP + EXULT_SHADED_DUMP_SCREEN with display = game size, scale 1), the lit edges are matched against
the unlit edges block by block (24x24, +-2 px, sub-pixel). Lighting may change brightness and add shadows but must
not move a pixel. Gates: median shift <= 0.35 px, 95th percentile <= 1.0 px, at most 3% of blocks moved over 1 px,
and no bend (3 or more of 4 neighbouring blocks moved the same way).

--self-test UNLIT_PNG checks the geometry check itself on one unlit frame (no GPU, no game): unchanged and
relit-looking copies must pass, a 2 px sine bend and a 2 px shift must fail. Exit 1 if any case comes out wrong.

Exit 0 once the tables are printed. --strict exits 1 when a gate fails (the headless test uses it).

  python3 tools/sir/relit-parity.py [--dir DIR] [--out DIR] [--strict] [--mask-file FILE] [--geometry DIR]
  python3 tools/sir/relit-parity.py --geometry DIR --no-look --strict

--out writes the cropped images (<kind>-<scene>.png) for the look page. --mask-file adds look regions, one per
line: "scene x0 y0 x1 y1" in 960x600 pixels (scene "all" for every scene). Needs numpy and PIL.
"""
import argparse
import os
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

SCENES = ["night-still", "night-walk", "day-street", "fight"]
W, H = 960, 600
GATE_CORR2, GATE_MEAN, GATE_ABS = 0.95, 3.0, 6.0
# Regions (x0, y0, x1, y1) not compared: Britannia Relit's corner clock.
MASKS = {"all": [(880, 0, 960, 30)]}
# The calibration frames live outside the engine repo; $RELIT_CALIBRATION_DIR or --dir names them.
DEFAULT_DIR = Path(os.environ.get("RELIT_CALIBRATION_DIR", "calibration"))


def crop_bars(a: np.ndarray) -> np.ndarray:
    lit = a.max(axis=2) > 0
    rows = np.where(lit.mean(axis=1) > 0.5)[0]
    cols = np.where(lit.mean(axis=0) > 0.5)[0]
    return a[rows.min() : rows.max() + 1, cols.min() : cols.max() + 1]


def load(path: Path) -> np.ndarray:
    """Window screenshot to a 960x600 RGB array without the letterbox bars."""
    crop = crop_bars(np.asarray(Image.open(path).convert("RGB")))
    return np.asarray(Image.fromarray(crop).resize((W, H), Image.LANCZOS))


def blur(a: np.ndarray) -> np.ndarray:
    return np.asarray(Image.fromarray(a).filter(ImageFilter.GaussianBlur(2)))


def keep_mask(scene: str) -> np.ndarray:
    keep = np.ones((H, W), bool)
    for x0, y0, x1, y1 in MASKS["all"] + MASKS.get(scene, []):
        keep[y0:y1, x0:x1] = False
    return keep


def luma(a: np.ndarray) -> np.ndarray:
    a = a.astype(float)
    return a[..., 0] * 0.2126 + a[..., 1] * 0.7152 + a[..., 2] * 0.0722


def corr(a: np.ndarray, b: np.ndarray, keep: np.ndarray) -> float:
    return float(np.corrcoef(luma(a)[keep], luma(b)[keep])[0, 1])


def diff(ours: np.ndarray, ref: np.ndarray, keep: np.ndarray) -> tuple:
    d = ours.astype(float)[keep] - ref.astype(float)[keep]
    return d.mean(axis=0), np.abs(d).mean(axis=0)


# --- Geometry: does the lit output keep every edge of the unlit frame where it was? ---
# James saw curved, warped paths in the R0 stills. Per 24x24 block the edge map of the output is matched against
# the unlit frame's within +-2 px (sub-pixel by a parabola fit). A block "moves" when its best shift is over
# GEO_MOVE px and beats no shift clearly (the correlation gain over the zero shift is over GEO_GAIN: shadow edges and
# repeating textures otherwise win by a hair). A bend is GEO_BEND or more moved blocks among four neighbours (2x2),
# all moved the same way: what a warp makes. Water is left out: the Relit water pass draws its own moving surf.
GEO_BLOCK, GEO_SEARCH, GEO_MOVE, GEO_GAIN, GEO_BEND = 24, 2, 1.0, 0.05, 3
GATE_GEO_MEDIAN, GATE_GEO_P95, GATE_GEO_MOVED = 0.35, 1.0, 0.03


def edge_map(a: np.ndarray) -> np.ndarray:
    """Gradient magnitude of luma over its local mean (so the light level drops out), lightly blurred."""
    l = luma(a) + 4.0
    local = np.asarray(Image.fromarray(np.clip(l, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(6))).astype(float)
    n = np.clip(l / (local + 4.0) * 100.0, 0, 255).astype(np.uint8)
    n = np.asarray(Image.fromarray(n).filter(ImageFilter.GaussianBlur(1.0))).astype(float)
    gx = np.zeros_like(n)
    gy = np.zeros_like(n)
    gx[:, 1:-1] = n[:, 2:] - n[:, :-2]
    gy[1:-1] = n[2:] - n[:-2]
    return np.hypot(gx, gy)


def _peak(cm: float, c0: float, cp: float) -> float:
    d = cm - 2.0 * c0 + cp
    return 0.0 if d >= 0 else 0.5 * (cm - cp) / d


def shift_field(ref: np.ndarray, img: np.ndarray) -> list:
    """(x, y, corr, dx, dy, gain) per block with enough edges."""
    h, w = ref.shape
    s, b = GEO_SEARCH, GEO_BLOCK
    out = []
    for y in range(s + 1, h - b - s - 1, b):
        for x in range(s + 1, w - b - s - 1, b):
            r = ref[y : y + b, x : x + b].ravel()
            if r.std() < 3.0:
                continue
            r = (r - r.mean()) / r.std()
            c = np.full((2 * s + 3, 2 * s + 3), -2.0)
            for dy in range(-s - 1, s + 2):
                for dx in range(-s - 1, s + 2):
                    q = img[y + dy : y + dy + b, x + dx : x + dx + b].ravel()
                    if q.std() > 1e-6:
                        c[dy + s + 1, dx + s + 1] = float(np.mean(r * (q - q.mean()) / q.std()))
            iy, ix = np.unravel_index(np.argmax(c[1:-1, 1:-1]), (2 * s + 1, 2 * s + 1))
            iy, ix = iy + 1, ix + 1
            best = c[iy, ix]
            fx = ix - s - 1 + _peak(c[iy, ix - 1], best, c[iy, ix + 1])
            fy = iy - s - 1 + _peak(c[iy - 1, ix], best, c[iy + 1, ix])
            out.append((x, y, best, fx, fy, best - c[s + 1, s + 1]))
    return out


def geometry(unlit: np.ndarray, lit: np.ndarray) -> dict:
    """Shift statistics of lit against unlit (both the game's own pixels; lit is cropped and resized if not)."""
    if unlit.shape != lit.shape:
        lit = crop_bars(lit)
        lit = np.asarray(Image.fromarray(lit).resize((unlit.shape[1], unlit.shape[0]), Image.LANCZOS))
    eu, el = edge_map(unlit), edge_map(lit)
    u = unlit.astype(int)
    water = (u[..., 2] > u[..., 0] + 60) & (u[..., 2] > u[..., 1] + 60)
    b = GEO_BLOCK
    field = [t for t in shift_field(eu, el) if t[2] > 0.5 and water[t[1] : t[1] + b, t[0] : t[0] + b].mean() < 0.2]
    mags = np.array([np.hypot(t[3], t[4]) for t in field]) if field else np.zeros(1)
    moved = {(t[0], t[1]): (t[3], t[4]) for t in field if np.hypot(t[3], t[4]) > GEO_MOVE and t[5] > GEO_GAIN}
    bends = 0
    for (x, y), (dx, dy) in moved.items():
        group = [moved.get((x + i * b, y + j * b)) for i in (0, 1) for j in (0, 1)]
        bends += len([g for g in group if g and g[0] * dx + g[1] * dy > 0]) >= GEO_BEND
    strong = eu > np.percentile(eu, 80)
    return {
        "blocks": len(field),
        "edge_corr": float(np.corrcoef(eu[strong], el[strong])[0, 1]),
        "median": float(np.median(mags)),
        "p95": float(np.percentile(mags, 95)),
        "moved": len(moved) / max(len(field), 1),
        "bends": bends,
        "worst": sorted(((round(float(np.hypot(*v)), 1), k) for k, v in moved.items()), reverse=True)[:2],
    }


def geometry_ok(g: dict) -> bool:
    return g["median"] <= GATE_GEO_MEDIAN and g["p95"] <= GATE_GEO_P95 and g["moved"] <= GATE_GEO_MOVED and g["bends"] == 0


def self_test(frame: Path) -> int:
    """The geometry check must pass an unchanged or relit-looking frame and fail warped ones (no GPU needed)."""
    u = np.asarray(Image.open(frame).convert("RGB"))
    h, w = u.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w].astype(float)

    def warp(dx: np.ndarray, dy: np.ndarray) -> np.ndarray:
        sx = np.clip(np.rint(xx - dx), 0, w - 1).astype(int)
        sy = np.clip(np.rint(yy - dy), 0, h - 1).astype(int)
        return u[sy, sx]

    # Darker with soft light bands: lighting, not geometry.
    shade = (0.55 + 0.35 * np.clip(np.sin(xx / 90.0) + 0.3, 0, 1))[..., None]
    cases = [
        ("unchanged", u, True),
        ("relit (darker, light bands)", np.clip(u * shade, 0, 255).astype(np.uint8), True),
        ("curved paths (2 px sine bend)", warp(2.0 * np.sin(yy / 60.0), 2.0 * np.sin(xx / 80.0)), False),
        ("shifted 2 px", warp(np.full_like(xx, 2.0), np.zeros_like(yy)), False),
    ]
    fails = 0
    for name, img, want in cases:
        got = geometry_ok(geometry(u, img))
        fails += got != want
        verdict = "ok" if got == want else "WRONG"
        print(f"self-test {name:<32} {'pass' if got else 'fail'} (want {'pass' if want else 'fail'}) {verdict}")
    return fails


def look_table(args) -> int:
    f3 = lambda v: " ".join(f"{x:5.1f}" for x in v)
    print(f"{'scene':<12} {'corr2 app':>9}  {'dRGB app':^17}  {'|d| app':^17}  {'corr cpu':^11}  {'dRGB rel (info)':^17}  gates")
    fails = 0
    for scene in SCENES:
        paths = {k: args.dir / f"{k}-{scene}.png" for k in ("ours-gpu", "ours-cpu")}
        paths["approved"] = args.dir / "approved" / f"ours-gpu-{scene}.png"
        missing = [str(p) for p in paths.values() if not p.exists()]
        if missing:
            print(f"{scene:<12} missing {', '.join(missing)}")
            fails += 1
            continue
        g, c, a = (load(paths[k]) for k in ("ours-gpu", "ours-cpu", "approved"))
        keep = keep_mask(scene)
        cc2 = corr(blur(g), blur(a), keep)
        mean_d, abs_d = diff(g, a, keep)
        cpu = f"{corr(c, g, keep):5.3f}/{corr(blur(c), blur(g), keep):5.3f}"
        theirs = args.dir / f"theirs-{scene}.png"
        t = load(theirs) if theirs.exists() else None
        rel = f3(diff(g, t, keep)[0]) if t is not None else f"{'-':^17}"
        gates = [cc2 >= GATE_CORR2, bool(np.all(np.abs(mean_d) <= GATE_MEAN)), bool(np.all(abs_d <= GATE_ABS))]
        verdict = " ".join(("pass" if ok else "FAIL") + "/" + n for ok, n in zip(gates, ("corr2", "mean", "abs")))
        fails += 0 if all(gates) else 1
        print(f"{scene:<12} {cc2:9.3f}  {f3(mean_d)}  {f3(abs_d)}  {cpu}  {rel}  {verdict}")
        if args.out:
            args.out.mkdir(parents=True, exist_ok=True)
            for k, img in (("theirs", t), ("ours-gpu", g), ("ours-cpu", c)):
                if img is not None:
                    Image.fromarray(img).save(args.out / f"{k}-{scene}.png")
    print(f"look gates (vs approved): corr2 >= {GATE_CORR2}, |dRGB| <= {GATE_MEAN}, |d| <= {GATE_ABS}; scenes failing: {fails}")
    return fails


def geometry_table(folder: Path) -> int:
    pairs = sorted(p for p in folder.glob("*-unlit.png") if (folder / p.name.replace("-unlit.png", "-lit.png")).exists())
    print(f"{'geometry':<28} {'blocks':>6} {'edge corr':>9} {'median':>6} {'p95':>5} {'moved':>6} {'bends':>5}  worst  gate")
    if not pairs:
        print(f"no <label>-unlit.png / <label>-lit.png pairs in {folder}")
        return 1
    fails = 0
    for p in pairs:
        unlit = np.asarray(Image.open(p).convert("RGB"))
        lit = np.asarray(Image.open(folder / p.name.replace("-unlit.png", "-lit.png")).convert("RGB"))
        g = geometry(unlit, lit)
        ok = geometry_ok(g)
        fails += 0 if ok else 1
        worst = ", ".join(f"{m} px at {xy[0]},{xy[1]}" for m, xy in g["worst"]) or "-"
        print(f"{p.name[:-10]:<28} {g['blocks']:6d} {g['edge_corr']:9.3f} {g['median']:6.2f} {g['p95']:5.2f} {g['moved']:6.1%} "
              f"{g['bends']:5d}  {worst}  {'PASS' if ok else 'FAIL'}")
    print(f"geometry gates: median <= {GATE_GEO_MEDIAN} px, p95 <= {GATE_GEO_P95} px, moved <= {GATE_GEO_MOVED:.0%}, no bend; "
          f"failing: {fails}")
    return fails


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", type=Path, default=DEFAULT_DIR)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--mask-file", type=Path)
    ap.add_argument("--geometry", type=Path)
    ap.add_argument("--no-look", action="store_true")
    ap.add_argument("--self-test", type=Path, metavar="UNLIT_PNG", help="check the geometry check on one unlit frame")
    args = ap.parse_args()
    if args.mask_file:
        for line in args.mask_file.read_text().splitlines():
            p = line.split()
            if len(p) == 5 and not line.lstrip().startswith("#"):
                MASKS.setdefault(p[0], []).append(tuple(int(v) for v in p[1:]))
    if args.self_test:
        return 1 if self_test(args.self_test) else 0
    fails = 0 if args.no_look else look_table(args)
    geo = args.geometry or (args.dir / "geometry" if (args.dir / "geometry").is_dir() else None)
    if geo:
        fails += geometry_table(geo)
    return 1 if args.strict and fails else 0


if __name__ == "__main__":
    sys.exit(main())
