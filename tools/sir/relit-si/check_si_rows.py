#!/usr/bin/env python3
"""Coverage of the [si] rows of hd_lights.txt, town by town (Serpent Isle).

Lists every shape that stands in Monitor, Fawn, Moonshade, Sleeping Bull and the Ice Plains (ground,
fixed objects and the new game's movable objects, read from the game's STATIC folder and a mod's data
folder, read only) and reports, per town:

  shapes            distinct shapes standing there
  with a row        shapes with any row of the [si] section (material, name word, list, light, magic, window)
  terrain           shapes of the terrain classes (ground, walls, roofs, trees, rocks: TFA classes 0 and 14)
  surface           of those, the ones with any row (material, name word, surf, paved, bare, window, light, magic...)
  default           of those, the ones where the loader's plain solid is right (walls, floors, carpets...)
  open              the rest: still to decide (listed by --detail)
  lights            shapes the game treats as lights (TFA light flag, shape_info light_data, shaded_light row)
  no light row      of those, the ones with no `light` row
  defaults          auto rows left at the defaults (comment says "default look")

The town boxes are the `region` rows of quest_places.txt, which tools/knowledge/sir-ask is built from
(Monitor, Fawn, Moonshade, Sleeping Bull), and ours for the Ice Plains.

    check_si_rows.py --static ".../STATIC" [--patch mod/serpent_restored/data] [--rows data/si/hd_lights.txt] \\
        [--detail] [--min-count 1] [--max-uncovered 0.15]

Exit status 1 if --max-uncovered is given and a town's open terrain share exceeds it.
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Set

sys.path.insert(0, str(Path(__file__).resolve().parent))
import si_data as sd  # noqa: E402

TERRAIN_CLASSES = (sd.TFA_CLASS_UNUSABLE, sd.TFA_CLASS_BUILDING)
# Terrain shapes whose default (a plain solid) is the right one, so that no row is wanted: the BG file
# leaves the same kinds unlisted.  They are counted apart from the shapes still to decide.
BY_DESIGN = re.compile(
    r"wall|floor|carpet|rug|fortress|pillar|column|crenellation|stairs|platform|door|bars|bridge|beam|plank"
    r"|highway|cell|chasm|statue|altar|monolith|broken|fence|cavefloor|gateway|pedestal", re.I)


def words_of(name: str) -> List[str]:
    return re.findall(r"[a-z]+", name.lower())


def name_word_material(name: str, name_words: Dict[str, List[str]]) -> Optional[str]:
    """The kind the loader's name words (rounded, stony, roof) give a shape, as hdlights.cc does."""
    kind = None
    for word in words_of(name):
        for cmd, match_words in name_words.items():
            if any(word == m.lower() or word == m.lower() + "s" for m in match_words):
                kind = cmd
    return kind


@dataclass
class TownReport:
    town: str
    shapes: int = 0
    with_row: int = 0
    terrain: int = 0
    with_material: int = 0
    by_design: int = 0
    lights: int = 0
    lights_no_row: int = 0
    defaults: int = 0
    no_row: List[int] = field(default_factory=list)
    no_material: List[int] = field(default_factory=list)
    no_light: List[int] = field(default_factory=list)
    counts: Dict[int, int] = field(default_factory=dict)

    @property
    def material_share(self) -> float:
        return self.with_material / self.terrain if self.terrain else 1.0

    @property
    def classified_share(self) -> float:
        return (self.with_material + self.by_design) / self.terrain if self.terrain else 1.0

    @property
    def row_share(self) -> float:
        return self.with_row / self.shapes if self.shapes else 1.0


def shape_has_row(shape: int, rows: sd.HdRows, name: str) -> bool:
    if any(s == shape for s, _ in rows.materials) or shape in rows.lights or shape in rows.magic or shape in rows.windows:
        return True
    if any(shape in lst for lst in rows.lists.values()):
        return True
    return name_word_material(name, rows.name_words) is not None


def is_game_light(shape: int, tfa: List[sd.Tfa], light_data: Dict, shaded_shapes: Set[int]) -> bool:
    if shape in shaded_shapes:
        return True
    if any(s == shape and b > 0 for (s, _f), b in light_data.items()):
        return True
    return bool(tfa[shape].light_source)


def analyse(towns: Dict[str, sd.TownShapes], names: Dict[int, str], tfa: List[sd.Tfa], rows: sd.HdRows,
            light_data: Dict, shaded_shapes: Set[int], default_rows: int) -> List[TownReport]:
    out = []
    for town, ts in towns.items():
        rep = TownReport(town)
        for (shape, _frame), n in ts.counts.items():
            rep.counts[shape] = rep.counts.get(shape, 0) + n
        for shape in sorted(rep.counts):
            if shape >= len(tfa):
                continue
            name = names.get(shape, "")
            rep.shapes += 1
            if shape_has_row(shape, rows, name):
                rep.with_row += 1
            else:
                rep.no_row.append(shape)
            if tfa[shape].shape_class in TERRAIN_CLASSES:
                rep.terrain += 1
                if shape_has_row(shape, rows, name):
                    rep.with_material += 1
                elif BY_DESIGN.search(name):
                    rep.by_design += 1
                else:
                    rep.no_material.append(shape)
            if is_game_light(shape, tfa, light_data, shaded_shapes):
                rep.lights += 1
                if shape not in rows.lights and shape not in rows.magic:
                    rep.lights_no_row += 1
                    rep.no_light.append(shape)
        rep.defaults = default_rows
        out.append(rep)
    return out


def format_table(reps: List[TownReport]) -> str:
    head = (f"{'town':<14}{'shapes':>7}{'row':>6}{'%':>6}{'terrain':>9}{'surface':>9}{'default':>9}{'open':>6}{'%':>6}"
            f"{'lights':>8}{'no light':>10}")
    lines = [head, "-" * len(head)]
    for r in reps:
        lines.append(f"{r.town:<14}{r.shapes:>7}{r.with_row:>6}{100 * r.row_share:>5.0f}%{r.terrain:>9}"
                     f"{r.with_material:>9}{r.by_design:>9}{len(r.no_material):>6}{100 * r.classified_share:>5.0f}%"
                     f"{r.lights:>8}{r.lights_no_row:>10}")
    return "\n".join(lines)


def format_detail(reps: List[TownReport], names: Dict[int, str], tfa: List[sd.Tfa], limit: int = 25) -> str:
    out = []
    for r in reps:
        out.append(f"\n{r.town}: terrain shapes still open (no surface row, not a plain solid), most common first")
        for s in sorted(r.no_material, key=lambda s: -r.counts[s])[:limit]:
            out.append(f"  {s:4d} {names.get(s, '?'):<24s} class {tfa[s].shape_class:<2d} x{r.counts[s]}")
        if r.no_light:
            out.append(f"{r.town}: lights with no light row")
            for s in r.no_light:
                out.append(f"  {s:4d} {names.get(s, '?'):<24s} x{r.counts[s]}")
    return "\n".join(out)


def main(argv: Optional[List[str]] = None) -> int:
    root = Path(__file__).resolve().parents[3]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--static", type=Path, required=True)
    ap.add_argument("--patch", type=Path)
    ap.add_argument("--rows", type=Path, default=root / "data/si/hd_lights.txt",
                    help="a file with a [si] section (data/si/hd_lights.txt or data/hd_lights.txt)")
    ap.add_argument("--quest-places", type=Path, default=None, help="quest_places.txt (the region rows)")
    ap.add_argument("--detail", action="store_true", help="also list the shapes with no row")
    ap.add_argument("--max-uncovered", type=float, help="fail if a town's open terrain exceeds this share")
    args = ap.parse_args(argv)

    src = sd.Static(args.static, args.patch)
    qp = args.quest_places or (root.parents[2] / "mod/serpent_restored/src/quest_places.txt")
    places = sd.read_places(qp if qp.is_file() else None)
    names, tfa = sd.read_names(src), sd.read_tfa(src)
    text = args.rows.read_text(encoding="utf-8")
    rows = sd.parse_hd_section(text)
    ld = sd.read_light_data(root / "data/si/shape_info.txt")
    shaded = {s for (s, _f), (sec, _v) in sd.read_shaded_light(root / "data/si/shaded_light.txt").items() if sec == "lights"}
    defaults = sum(1 for line in text.splitlines() if "default look" in line)
    reps = analyse(sd.survey_game(src, places), names, tfa, rows, ld, shaded, defaults)
    print(f"{args.rows}: {rows.rows} rows, {rows.auto_rows} auto, {rows.hand_rows} hand, {defaults} left at the default look")
    print(format_table(reps))
    if args.detail:
        print(format_detail(reps, names, tfa))
    if args.max_uncovered is not None and any(1 - r.classified_share > args.max_uncovered for r in reps):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
