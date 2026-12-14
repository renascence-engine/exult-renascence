#!/usr/bin/env python3
"""Make hires_overlays.flx: the existing pixel art of the party health display and the shortcut bar,
upscaled 2x, 3x and 4x with Scale2x/Scale3x (no blending), in one palette of at most 192 colours.

  make_hires.py --game si --static "<game>/STATIC" --data <engine>/data --out data/si/hires_overlays.flx

See README.md and docs/hires_overlays.md.
"""
import argparse
import re
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
import pack_flx
import quantise
import scale
import u7shapes

SOURCES = ["shapes", "gumps", "paperdol", "sprites", "faces", "exult", "game", "shortcut"]
VGA_SELECT = {0: "shortcut", 1: "shapes", 2: "gumps", 3: "paperdol"}  # gump_info.txt "select .vga"
SCALES = (2, 3, 4)


def source_file(name, static, data, paperdol=None):
    return {
        "shapes": static / "SHAPES.VGA",
        "gumps": static / "GUMPS.VGA",
        "paperdol": paperdol or static / "PAPERDOL.VGA",
        "sprites": static / "SPRITES.VGA",
        "faces": static / "FACES.VGA",
        "exult": data / "exult.flx",
        "shortcut": data / "shortcutbar.vga",
    }[name]


def find(static, name):
    """Case-insensitive file lookup (the DOS files are upper case)."""
    for p in static.iterdir():
        if p.name.lower() == name.lower():
            return p
    return static / name


def parse_list(list_path, data):
    """Wanted (source, shape, frame or None for all)."""
    want = []
    for line in list_path.read_text().splitlines():
        line = line.split("#")[0].strip()
        if not line:
            continue
        parts = line.split()
        if parts[0] == "shortcut-icons":
            for row in (data / parts[1]).read_text().splitlines():
                m = re.match(r":(\d+)/(\d+)/(-?\d+)/(\d+)/(\d+)(?:/(-?\d+))?(?:/(-?\d+)/(-?\d+)/(-?\d+))?(?:/(-?\d+))?", row.strip())
                if not m:
                    continue
                vga, shape, frame = int(m.group(3)), int(m.group(4)), int(m.group(5))
                if vga in VGA_SELECT:
                    want.append((VGA_SELECT[vga], shape, frame))
                    extra = int(m.group(6)) if m.group(6) else -1
                    if extra >= 0:
                        want.append((VGA_SELECT[vga], shape, extra))
                    fb = int(m.group(7)) if m.group(7) else -1
                    if fb in VGA_SELECT and m.group(8):
                        want.append((VGA_SELECT[fb], int(m.group(8)), int(m.group(9))))
        elif parts[0] == "paperdol-heads":
            info = (data / parts[1])
            if not info.exists():
                continue
            section = False
            for row in info.read_text().splitlines():
                if row.startswith("%%section characters"):
                    section = True
                elif row.startswith("%%endsection"):
                    section = False
                elif section and row.startswith(":"):
                    f = [x.strip() for x in row[1:].split("/")]
                    if len(f) >= 8:  # shp/fmale/trans/bsh/bf/hds/hf/hh
                        for frame in (f[6], f[7]):
                            want.append(("paperdol", int(f[5]), int(frame)))
        elif parts[0] == "tools":
            for row in (data / parts[1]).read_text().splitlines():
                p = row.split("#")[0].split()
                if len(p) >= 3 and p[0] in ("tool", "currency"):
                    # tool NAME SHAPE [FRAME] / currency SHAPE
                    nums = [int(x) for x in p[1:] if x.lstrip("-").isdigit()]
                    if nums:
                        want.append(("shapes", nums[0], nums[1] if len(nums) > 1 else 0))
        else:
            frame = None if parts[2] == "*" else int(parts[2])
            want.append((parts[0], int(parts[1]), frame))
    return want


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", required=True)
    ap.add_argument("--static", required=True, type=Path)
    ap.add_argument("--data", required=True, type=Path, help="engine data dir (exult.flx, shortcutbar.vga) ")
    ap.add_argument("--game-data", type=Path, help="data/<game> dir (gump_info.txt...); default data/<game>")
    ap.add_argument("--paperdol", type=Path, help="paperdoll file (Black Gate: data/bg/bg_paperdol.vga)")
    ap.add_argument("--bundle", action="store_true",
                    help="only art Exult ships itself (exult.flx, shortcutbar.vga): the set that goes in the repo. Without it,"
                         " the game's own art (faces, item icons) is included too, for a set in a player's own patch folder")
    ap.add_argument("--list", type=Path, default=Path(__file__).parent / "hires_overlays.txt")
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    gdata = a.game_data or a.data / a.game
    game_pal = u7shapes.read_palette(find(a.static, "PALETTES.FLX"), 0)

    class Dirs:  # lookups for list directives resolve in the game's data dir first
        def __truediv__(self, n):
            return gdata / n if (gdata / n).exists() else a.data / n

    wanted = parse_list(a.list, Dirs())
    cache = {}
    sprites = {}  # (source, shape, frame) -> Frame
    owned = {"exult", "shortcut"}
    for src, shape, frame in wanted:
        if a.bundle and src not in owned:
            continue
        if src not in cache:
            f = source_file(src, a.static, a.data, a.paperdol)
            f = find(a.static, f.name) if f.parent == a.static else f
            cache[src] = u7shapes.read_flex(f) if f.exists() else []
        recs = cache[src]
        if shape >= len(recs):
            continue
        frames = u7shapes.read_shape(recs[shape])
        for fr in ([frame] if frame is not None else range(len(frames))):
            if fr < len(frames) and frames[fr] and (src, shape, fr) not in sprites:
                sprites[(src, shape, fr)] = frames[fr]
    used = set()
    for fr in sprites.values():
        for row in fr.pixels:
            used.update(row)
    palette, remap = quantise.build_palette(used, game_pal)
    lut = np.array([remap.get(i, 255) for i in range(256)], dtype=np.uint8)
    pal_rec = bytearray(1024)
    for i, (r, g, b) in enumerate(palette):
        pal_rec[i * 4:i * 4 + 4] = bytes([r, g, b, 255])
    records = [bytes(pal_rec), b""]
    manifest = [f"# hires_overlays_{a.game}: {len(sprites)} sprites at scales {SCALES}. source shape frame scale record"]
    for (src, shape, fr), frame in sorted(sprites.items()):
        base = lut[np.array(frame.pixels, dtype=np.uint8)]
        for sc in SCALES:
            up = scale.upscale(base, sc)
            records.append(pack_flx.sprite_record(up.shape[1], up.shape[0], frame.xleft * sc, frame.yabove * sc, up.flatten()))
            manifest.append(f"{src} {shape} {fr} {sc} {len(records) - 1}")
    records[1] = ("\n".join(manifest) + "\n").encode()
    pack_flx.write_flex(a.out, f"Exult SIR hi-res overlays ({a.game})", records)
    print(f"{a.out}: {len(sprites)} sprites, {len(palette)} colours, {a.out.stat().st_size} bytes")


if __name__ == "__main__":
    main()
