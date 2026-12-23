#!/usr/bin/env python3
"""Draft the [si] section of hd_lights.txt for the Relit port (Serpent Isle).

Reads (never writes) the game's STATIC folder, our data/si/shaded_light.txt and shape_info.txt,
and an environment.txt of material classes.  Writes data/si/hd_lights.txt: a "[si]" section in the
format the port's loader (imagewin/relit/hdlights.cc, relit_data.cc) reads.  Every row it makes ends
in "# auto: <where it came from>".  Rows made by hand sit below the "<<< AUTO" marker and end in
"# draft, to tune"; a re-run replaces only the auto block and keeps the hand block, so a tuning
round is never overwritten.  Re-run it after the loader format changes: the format is in one place
(the *_row functions below).

Edition T.  hd_lights.txt format: Britannia Relit's (GPL), see docs/sir/relit-si-data.md.

    gen_si_rows.py --static "<.../Ultima VII - Serpent Isle/STATIC>" [--patch mod/.../data] \\
        [--out data/si/hd_lights.txt] [--check] [--merged-out /tmp/hd_lights_merged.txt]
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import si_data as sd  # noqa: E402

AUTO_BEGIN = "# >>> AUTO: written by tools/sir/relit-si/gen_si_rows.py; re-run it, do not edit by hand"
AUTO_END = "# <<< AUTO"
HAND_TAG = "draft, to tune"

# Relit's materials (hdlights.cc) for the classes of environment.txt (environment_core.h).  A class
# with no entry gives no row: snow and glass are drawn by the weather and glass passes, people are
# not shapes of the ground.
ENV_TO_RELIT: Dict[str, str] = {
    "stone": "solid", "mud": "sand", "wood": "solid", "water": "water", "grass": "grass", "roof": "roof",
    "leaves": "rounded", "sand": "sand", "ice": "polished", "metal": "solid",
}

# Name rules for the surface kind of a shape: (regex on the whole item name, kind, extra test).
# First match wins.  They are the rules the BG rows follow; the names come from TEXT.FLX.
TREE_NAME = re.compile(r"^(tree|dead tree|evergreen|cypress tree|baobab tree|maple tree|silverleaf tree)$", re.I)
FLOOR_PIECE = re.compile(r"^(tile|stone floor|tile floor)$", re.I)
GRASS_NAME = re.compile(r"^(grass|sandy grass|grassy mud|rocky grass)$", re.I)
SAND_NAME = re.compile(r"^(sand|dirt|mud)$", re.I)
PAVED_NAME = re.compile(r"^(cobblestone|sidewalk|tile|tile floor|stone floor|wood floor|planking|carpet)$", re.I)
WATER_NAME = re.compile(r"^(water|icy water|waves|surf|waterfall|water trough|muddy bank)$", re.I)
CAVE_NAME = re.compile(r"^cavern$", re.I)
FOUNTAIN_NAME = re.compile(r"^fountain$", re.I)
GLASS_NAME = re.compile(r"^(/potion//s|bottle|glass item|hourglass|vial|flask)$", re.I)
GOLD_NAME = re.compile(r"^/gold (coin|nugget|bar)//s$", re.I)
DUSTY_NAME = re.compile(r"^(cobwebs|skeleton|bear skeleton|bones|coffin|dust)$", re.I)
BARE_NAME = re.compile(r"^(pennant|banner|flag|prow|snow mountain|mountain|ice wall|drift)$", re.I)
JOINED_NAME = re.compile(r"^(snow mountain|mountain)$", re.I)
DUSTED_NAME = re.compile(r"^(weeds|small rock|rock|reeds|stalks|brambles|stump)$", re.I)
LADEN_NAME = re.compile(r"^evergreen$", re.I)
SMOKE_NAME = re.compile(r"^chimney$", re.I)
SHIP_NAME = re.compile(r"^(mast|prow|deck|ship|ship's hold|ship rails|sails|barge)$", re.I)
MAGIC_ITEM = re.compile(r"^magic (helm|shield|armor|armour|leggings|gauntlets|gorget|sword|axe|bow)$", re.I)
STREET_NAME = re.compile(r"^(lit lamp|firepit|campfire|fire|burning urn)$", re.I)

# Colours and flicker of well-known light sources, by item name (Britannia Relit's values for the same sources).
LIGHT_LOOKS: List[Tuple[re.Pattern, str, float, float]] = [
    (re.compile(r"campfire|firepit|^fire$|fireplace|burning"), "#ff8a3a", 1.2, 1.0),
    (re.compile(r"fire field|flamer|flame|fire sword|firedoom"), "#ff7a30", 1.0, 0.5),
    (re.compile(r"sconce"), "#ffa050", 0.8, 0.9),
    (re.compile(r"torch"), "#ff9a45", 1.0, 0.8),
    (re.compile(r"candle|light source"), "#ffb868", 0.5, 0.9),
    (re.compile(r"lamp|lantern"), "#ffc474", 0.0, 0.85),
    (re.compile(r"stove|hearth|burner"), "#ff8a40", 0.6, 0.4),
    (re.compile(r"lightning"), "#9ab8ff", 0.3, 0.5),
]
DEFAULT_LOOK = ("#ffd6aa", 0.3, 0.7)  # the formula's colour of shaded_light.txt; steady-ish; a little over half way up

# Known cases (full-analysis 6.6): the lamp 526 sways, and the lamp's pool of light 440 is the lamp's own work.
KNOWN_ROWS: List[Tuple[str, str]] = [
    ("light  440  *  0  #fff0d0  0.0  0.5", "known case: lamp disc 440 gives no light of its own"),
    ("hide   440", "known case: lamp disc 440 is not painted (the lamp lights the ground)"),
    ("sway   526", "known case: lamp 526 sways and breathes"),
]


@dataclass(frozen=True)
class Row:
    text: str
    why: str

    def line(self) -> str:
        return f"{self.text:<44s} # auto: {self.why}"


@dataclass
class Inputs:
    names: Dict[int, str]
    tfa: List[sd.Tfa]
    light_data: Dict[Tuple[int, int], int]
    shaded: Dict[Tuple[int, int], Tuple[str, List[Optional[int]]]]
    env: Dict[Tuple[int, int], str]
    env_windows: Dict[int, List[int]]


def shape_name(inp: Inputs, shape: int) -> str:
    return inp.names.get(shape, "")


# ----------------------------------------------------------------------------- materials
def material_kind(inp: Inputs, shape: int) -> Tuple[Optional[str], str]:
    """(kind, why) for a shape, or (None, '') when the defaults and the name words suffice."""
    name = shape_name(inp, shape)
    t = inp.tfa[shape] if shape < len(inp.tfa) else None
    cls = inp.env.get((shape, -1))
    if cls:
        kind = ENV_TO_RELIT.get(cls)
        return (kind, f"class {cls}") if kind else (None, "")
    if t is None:
        return None, ""
    if name == "ethereal void":
        return "void", "name ethereal void"
    if name == "surf" or name == "waves":
        return "water", f"name {name}, flag water"
    if t.water and t.shape_class == sd.TFA_CLASS_UNUSABLE and t.lift_dim == 0:
        return "water", "flag water"
    if WATER_NAME.match(name):
        return "water", f"name {name}"
    if CAVE_NAME.match(name):
        return "cave", f"name {name}"
    if TREE_NAME.match(name) and t.lift_dim >= 5:
        return "forest", f"name {name}, height {t.lift_dim}"
    if FLOOR_PIECE.match(name):
        return "polished", f"name {name}"
    if name == "floor" and t.shape_class == sd.TFA_CLASS_BUILDING:
        return "polished", "name floor, class building"
    if name in ("ice", "icy floor") and t.lift_dim == 0:
        return "polished", f"name {name}"
    if GRASS_NAME.match(name):
        return "grass", f"name {name}"
    if SAND_NAME.match(name):
        return "sand", f"name {name}"
    if FOUNTAIN_NAME.match(name):
        return "water", f"name {name}"
    return None, ""


def material_rows(inp: Inputs) -> List[Row]:
    rows = []
    for shape in range(len(inp.tfa)):
        kind, why = material_kind(inp, shape)
        if kind:
            rows.append(Row(f"material {shape} {kind}", f"{why} ({shape_name(inp, shape) or 'no name'})"))
    return rows


def listed_rows(inp: Inputs) -> List[Row]:
    """One-per-shape list rows chosen by name: surf, paved, fountain, smoke, glass, gold, dusty, bare..."""
    rules = [
        ("surf", lambda n, t: n == "surf"),
        ("paved", lambda n, t: bool(PAVED_NAME.match(n)) and t.lift_dim == 0 and t.shape_class == 0),
        ("fountain", lambda n, t: bool(FOUNTAIN_NAME.match(n))),
        ("smoke", lambda n, t: bool(SMOKE_NAME.match(n))),
        ("glass", lambda n, t: bool(GLASS_NAME.match(n))),
        ("gold", lambda n, t: bool(GOLD_NAME.match(n))),
        ("dusty", lambda n, t: bool(DUSTY_NAME.match(n))),
        ("bare", lambda n, t: bool(BARE_NAME.match(n))),
        ("joined", lambda n, t: bool(JOINED_NAME.match(n))),
        ("dusted", lambda n, t: bool(DUSTED_NAME.match(n))),
        ("laden", lambda n, t: bool(LADEN_NAME.match(n))),
    ]
    rows = []
    for cmd, test in rules:
        for shape in range(len(inp.tfa)):
            name = shape_name(inp, shape)
            if name and test(name, inp.tfa[shape]):
                rows.append(Row(f"{cmd} {shape}", f"name {name}"))
    out = rows
    # ships and street_lights are one row each in relit_data.h (a list of shapes).
    for cmd, rx in (("ships", SHIP_NAME), ("street_lights", STREET_NAME)):
        hits = [(n, shape_name(inp, n)) for n in range(len(inp.tfa)) if rx.match(shape_name(inp, n))]
        if hits:
            out.append(Row(f"{cmd} " + " ".join(str(n) for n, _ in hits),
                           "names " + ", ".join(sorted({nm for _, nm in hits}))))
    out.append(Row("rock_flats 48 12", "names ethereal void, void"))
    out.append(Row("star_flat 48 4", "name ethereal void (the night sky of the ether)"))
    return out


def env_window_rows(inp: Inputs) -> List[Row]:
    """'window' rows of environment.txt, kept only when the shape's name is a window or a wall."""
    rows = []
    for shape, frames in sorted(inp.env_windows.items()):
        name = shape_name(inp, shape)
        if not re.search(r"window|glass|wall|shutter", name, re.I):
            continue
        fr = ",".join(str(f) for f in frames) if frames else "*"
        rows.append(Row(f"window {shape} {fr}", f"environment.txt window ({name})"))
        rows.append(Row(f"daylight_frames {shape} {fr}" if frames else f"daylight {shape}", f"environment.txt window ({name})"))
    return rows


# ----------------------------------------------------------------------------- lights
def relit_brightness(pct: Optional[int], flags: int, game_b: Optional[int]) -> str:
    """shaded_light brightness percent -> Relit's scale (candle 1, torch 5, lamp 7); '-' = the game's own."""
    if flags & 2:
        return "0"
    if pct is None:
        return "-"
    # shaded_light's formula: percent = 50 + 10 * b.
    return str(max(1, min(10, round((pct - 50) / 10))))


def light_look(name: str) -> Tuple[str, float, float, str]:
    low = name.lower()
    for rx, colour, flicker, height in LIGHT_LOOKS:
        if rx.search(low):
            return colour, flicker, height, "by name"
    return DEFAULT_LOOK[0], DEFAULT_LOOK[1], DEFAULT_LOOK[2], "default look"


def light_rows(inp: Inputs) -> List[Row]:
    """`light` rows: shaded_light 'lights' rows and every shape the game gives a brightness (light_data)."""
    frames_of: Dict[int, set] = {}
    for (shape, frame), (section, _f) in inp.shaded.items():
        if section == "lights":
            frames_of.setdefault(shape, set()).add(frame)
    for (shape, frame), b in inp.light_data.items():
        if b > 0 or shape in frames_of:
            frames_of.setdefault(shape, set()).add(frame)
    rows = []
    for shape in sorted(frames_of):
        name = shape_name(inp, shape)
        if name == "moongate":
            continue
        colour, flicker, height, how = light_look(name)
        positive = any(inp.light_data.get((shape, f), 1) > 0 for f in frames_of[shape])
        t = inp.tfa[shape]
        for frame in sorted(frames_of[shape]):
            gb = inp.light_data.get((shape, frame))
            if gb is None and frame != -1:
                gb = inp.light_data.get((shape, -1))
            srow = inp.shaded.get((shape, frame))
            fields: List[Optional[int]] = list(srow[1]) if srow and srow[0] == "lights" else []
            fields += [None] * (7 - len(fields))
            pct, r, g, b, h, flg = fields[1], fields[2], fields[3], fields[4], fields[5], fields[6] or 0
            if gb == 0 and not (positive and srow is None):
                continue
            bright = "0" if gb == 0 else relit_brightness(pct, flg, gb)
            col, colour_why = colour, how
            if None not in (r, g, b):
                col, colour_why = f"#{r:02x}{g:02x}{b:02x}", "shaded_light colour"
            hgt = height
            if h is not None and h >= 0 and t.lift_dim > 0:
                hgt, how_h = round(min(1.0, h / t.lift_dim), 2), "row height"
            else:
                how_h = how
            fl = "*" if frame == -1 else str(frame)
            src = f"light row {shape}/{frame}" if srow else f"light_data {shape}/{frame}"
            rows.append(Row(
                f"light {shape} {fl} {bright} {col} {flicker:.1f} {hgt:.2f}",
                f"{src}, brightness {gb if gb is not None else '-'}->{bright}, colour {colour_why}, "
                f"flicker/height {how_h} ({name})"))
    return rows


def magic_rows(inp: Inputs) -> List[Row]:
    rows = []
    for (shape, frame), (section, f) in sorted(inp.shaded.items()):
        name = shape_name(inp, shape)
        f = list(f) + [None] * (7 - len(f))
        if name == "moongate":
            rows.append(Row(f"magic {shape} own 3 portal", f"light row {shape}/{frame}, glow flag ({name})"))
        elif section == "glows":
            colour = f"#{f[2]:02x}{f[3]:02x}{f[4]:02x}" if None not in (f[2], f[3], f[4]) else "#96beff"
            pct = f[1] or 90
            strength = 1 if pct <= 90 else 2 if pct <= 110 else 3
            style = " energy" if name == "energy field" else ""
            rows.append(Row(f"magic {shape} {colour} {strength}{style}", f"glow row {shape}/{frame}, brightness {pct} ({name})"))
    for shape in range(len(inp.tfa)):
        name = shape_name(inp, shape)
        if MAGIC_ITEM.match(name):
            rows.append(Row(f"magic {shape} #9ec8ff 1", f"name {name}"))
    return rows


def name_word_rows() -> List[Row]:
    """The words the port's loader already knows, so a [si] section reads like the [bg] one."""
    return [
        Row("rounded  tree bush plant shrub fern flower hay cactus mushroom", "name words, as [bg]"),
        Row("rounded  vine reed stump haystack", "name words, as [bg]"),
        Row("stony    rock boulder mountain stalagmite", "name words, as [bg]"),
        Row("roof     roof", "name words, as [bg]"),
    ]


def build_auto(inp: Inputs) -> List[str]:
    out: List[str] = []

    def block(title: str, rows: List[Row]) -> None:
        out.append(f"# {title} ({len(rows)} rows)")
        out.extend(r.line() for r in rows)

    block("Name words", name_word_rows())
    block("Surface kinds: environment.txt classes, TFA flags, item names", material_rows(inp))
    block("Surfaces by name: surf, paved, fountains, smoke, glass, gold, snow, ships, street lights", listed_rows(inp))
    block("Windows from environment.txt", env_window_rows(inp))
    block("Lights: shaded_light.txt rows and shape_info light_data, on Relit's scale", light_rows(inp))
    block("Known cases", [Row(t, w) for t, w in KNOWN_ROWS])
    block("Magic: glows, moongates, enchanted gear", magic_rows(inp))
    return out


# ----------------------------------------------------------------------------- the file
HEADER = [
    "[si]",
    "# Serpent Isle rows for the Relit lighting (hd_lights.txt format of Britannia Relit, GPL-2.0-or-later).",
    "# Edition T.  Rows ending in '# auto:' are drafted by tools/sir/relit-si/gen_si_rows.py; rows ending in",
    f"# '# {HAND_TAG}' are by hand.  A row with neither has been tuned.",
    "# This is the [si] section of data/hd_lights.txt (see docs/sir/relit-si-data.md).",
]


def compose(auto: List[str], hand: List[str]) -> str:
    return "\n".join(HEADER + [AUTO_BEGIN] + auto + [AUTO_END] + hand) + "\n"


def read_hand_block(path: Path, seed: Path) -> List[str]:
    """What follows the AUTO marker in the existing output, else the seed file's lines."""
    if path.is_file():
        lines = path.read_text(encoding="utf-8").splitlines()
        if AUTO_END in lines:
            return lines[lines.index(AUTO_END) + 1:]
    if seed.is_file():
        return seed.read_text(encoding="utf-8").splitlines()
    return []


def merge_section(base_text: str, si_text: str) -> str:
    """The port's hd_lights.txt with its [si] section replaced by ours (a scratch copy for a preview)."""
    lines = base_text.splitlines()
    keep: List[str] = []
    skipping = False
    for line in lines:
        head = sd.strip_comment(line).split()
        if head and head[0].startswith("["):
            skipping = head[0].lower() == "[si]"
        if not skipping:
            keep.append(line)
    return "\n".join(keep) + "\n" + si_text


def load_inputs(static: Path, patch: Optional[Path], root: Path, environment: Optional[Path]) -> Inputs:
    src = sd.Static(static, patch)
    env_path = environment or root / "tools/mui/tests/environment/environment.txt"
    env_windows: Dict[int, List[int]] = {}
    if env_path.is_file():
        for line in env_path.read_text(encoding="utf-8").splitlines():
            f = line.split("#")[0].split()
            if len(f) >= 3 and f[0] == "window":
                frames = env_windows.setdefault(int(f[1]), [])
                if f[2] != "*" and int(f[2]) not in frames:
                    frames.append(int(f[2]))
    return Inputs(
        names=sd.read_names(src), tfa=sd.read_tfa(src),
        light_data=sd.read_light_data(root / "data/si/shape_info.txt"),
        shaded=sd.read_shaded_light(root / "data/si/shaded_light.txt"),
        env=sd.read_environment(env_path), env_windows=env_windows)


def main(argv: Optional[List[str]] = None) -> int:
    root = Path(__file__).resolve().parents[3]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--static", type=Path, required=True, help="the game's STATIC folder (read only)")
    ap.add_argument("--patch", type=Path, help="a mod's data folder laid over STATIC (read only)")
    ap.add_argument("--environment", type=Path, help="environment.txt (default: the Mui test file)")
    ap.add_argument("--out", type=Path, default=root / "data/si/hd_lights.txt")
    ap.add_argument("--hand-seed", type=Path, default=Path(__file__).resolve().parent / "hand_rows.txt")
    ap.add_argument("--merged-out", type=Path, help="also write the port's data/hd_lights.txt with this [si] section")
    ap.add_argument("--check", action="store_true", help="exit 1 if --out is not what a run would write")
    args = ap.parse_args(argv)

    inp = load_inputs(args.static, args.patch, root, args.environment)
    text = compose(build_auto(inp), read_hand_block(args.out, args.hand_seed))
    if args.check:
        same = args.out.is_file() and args.out.read_text(encoding="utf-8") == text
        print("up to date" if same else f"{args.out} differs from a fresh run")
        return 0 if same else 1
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8")
    if args.merged_out:
        base = (root / "data/hd_lights.txt").read_text(encoding="utf-8")
        args.merged_out.write_text(merge_section(base, text), encoding="utf-8")
    rows = sd.parse_hd_section(text)
    print(f"wrote {args.out}: {rows.rows} rows ({rows.auto_rows} auto, {rows.hand_rows} hand)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
