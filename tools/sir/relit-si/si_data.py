"""Readers shared by gen_si_rows.py and check_si_rows.py (Serpent Isle, read only).

Everything here reads files and returns plain Python values.  Nothing writes to the
game folders.  Shape numbers come from the data; none are fixed in this module except
the format constants of the U7 files themselves.

Edition T (shared technology).  Format of hd_lights.txt: Britannia Relit's, see
docs/sir/relit-si-data.md for the credit.
"""
from __future__ import annotations

import io
import re
import struct
import zipfile
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, Iterator, List, Optional, Set, Tuple

MAP_SUPERCHUNKS = 12  # 12 x 12 superchunks of 16 x 16 chunks of 16 x 16 tiles
IREG_EXTENDED = 254
IREG_EXTENDED2 = 253
IREG_SPECIAL = 255
IREG_ENDMARK = 2
TFA_CLASS_HATCHABLE = 7
TFA_CLASS_BUILDING = 14
TFA_CLASS_UNUSABLE = 0
SHAPES = 1024


# ----------------------------------------------------------------------------- files
class Static:
    """The game's STATIC folder with an optional patch folder laid over it (by file name)."""

    def __init__(self, static: Path, patch: Optional[Path] = None) -> None:
        self.static = Path(static)
        self.patch = Path(patch) if patch else None

    def find(self, name: str) -> Optional[Path]:
        for base in (self.patch, self.static):
            if base is None or not base.is_dir():
                continue
            for p in base.iterdir():
                if p.name.lower() == name.lower():
                    return p
        return None

    def read(self, name: str) -> bytes:
        p = self.find(name)
        if p is None:
            raise FileNotFoundError(f"{name} not found in {self.patch or ''} {self.static}")
        return p.read_bytes()


def flex_entries(data: bytes) -> List[bytes]:
    """Entries of an Ultima VII flex file (an empty entry is b'')."""
    if len(data) < 0x80:
        return []
    count = struct.unpack_from("<I", data, 0x54)[0]
    out: List[bytes] = []
    for i in range(count):
        off, length = struct.unpack_from("<II", data, 0x80 + 8 * i)
        out.append(data[off:off + length] if length else b"")
    return out


# ----------------------------------------------------------------------------- shapes
@dataclass(frozen=True)
class Tfa:
    """The three TFA.DAT bytes of a shape, read the way Exult's Shape_info does."""

    b0: int
    b1: int
    b2: int

    @property
    def animated(self) -> bool:
        return bool(self.b0 & 4)

    @property
    def solid(self) -> bool:
        return bool(self.b0 & 8)

    @property
    def water(self) -> bool:
        return bool(self.b0 & 16)

    @property
    def lift_dim(self) -> int:
        return self.b0 >> 5

    @property
    def shape_class(self) -> int:
        return self.b1 & 15

    @property
    def door(self) -> bool:
        return bool(self.b1 & 0x20)

    @property
    def transparent(self) -> bool:
        return bool(self.b1 & 0x80)

    @property
    def light_source(self) -> bool:
        return bool(self.b2 & 0x40)

    @property
    def translucent(self) -> bool:
        return bool(self.b2 & 0x80)

    @property
    def xtiles(self) -> int:
        return 1 + (self.b2 & 7)

    @property
    def ytiles(self) -> int:
        return 1 + ((self.b2 >> 3) & 7)


def read_tfa(src: Static) -> List[Tfa]:
    data = src.read("TFA.DAT")
    return [Tfa(*data[3 * i:3 * i + 3]) for i in range(min(SHAPES, len(data) // 3))]


def read_names(src: Static) -> Dict[int, str]:
    """Item names: TEXT.FLX entry N is the name of shape N."""
    p = src.find("TEXT.FLX")
    if p is None:
        return {}
    ents = flex_entries(p.read_bytes())
    names: Dict[int, str] = {}
    for i in range(min(SHAPES, len(ents))):
        raw = ents[i].split(b"\0")[0].decode("latin-1").strip()
        if raw:
            names[i] = raw
    return names


# ----------------------------------------------------------------------------- the world
Obj = Tuple[int, int, int, int]  # shape, frame, tile x, tile y


def read_ground(src: Static) -> Iterator[Obj]:
    """Every ground tile of the map: (shape, frame, x, y), x and y in world tiles."""
    chunks = src.read("U7CHUNKS")
    umap = src.read("U7MAP")
    n = MAP_SUPERCHUNKS
    for sy in range(n):
        for sx in range(n):
            base = (sy * n + sx) * 256 * 2
            for ci in range(256):
                cid = struct.unpack_from("<H", umap, base + 2 * ci)[0]
                cx, cy = ci % 16, ci // 16
                for ti in range(256):
                    v = struct.unpack_from("<H", chunks, cid * 512 + 2 * ti)[0]
                    yield (v & 0x3FF, v >> 10,
                           (sx * 16 + cx) * 16 + ti % 16, (sy * 16 + cy) * 16 + ti // 16)


def read_ifix(src: Static) -> Iterator[Obj]:
    """Fixed objects (walls, roofs, trees...) from the U7IFIXnn files."""
    n = MAP_SUPERCHUNKS
    for ss in range(n * n):
        data = src.find(f"U7IFIX{ss:02X}")
        if data is None:
            continue
        sx, sy = ss % n, ss // n
        for ci, ent in enumerate(flex_entries(data.read_bytes())):
            cx, cy = ci % 16, ci // 16
            for o in range(0, len(ent) - 3, 4):
                tx, ty = ent[o] >> 4, ent[o] & 15
                shp = ent[o + 2] + 256 * (ent[o + 3] & 3)
                frm = ent[o + 3] >> 2
                yield (shp, frm, (sx * 16 + cx) * 16 + tx, (sy * 16 + cy) * 16 + ty)


def read_ireg_file(data: bytes, sx: int, sy: int, tfa: List[Tfa]) -> Iterator[Obj]:
    """Objects of one U7IREG file that stand on the map (contents of containers are skipped).

    Follows Game_map::read_ireg_objects (gamemap.cc).  Eggs are told from containers by the
    hatchable shape class in TFA.DAT, as Exult does.
    """
    pos = 0
    depth = 0  # >0: inside a container's contents
    size = len(data)
    while pos < size:
        entlen = data[pos]
        pos += 1
        if entlen in (0, 1):
            if depth:
                depth -= 1
            continue
        if entlen == 2:
            pos += 2
            continue
        if entlen == IREG_SPECIAL:
            # 255, then (type, len16, data) records until an end mark.
            while pos < size and data[pos] != IREG_ENDMARK:
                if pos + 3 > size:
                    return
                length = struct.unpack_from("<H", data, pos + 1)[0]
                pos += 3 + length
            pos += 1
            continue
        extended = 0
        if entlen in (IREG_EXTENDED, IREG_EXTENDED2):
            extended = 1 if entlen == IREG_EXTENDED else 0
            if pos >= size:
                return
            entlen = data[pos]
            pos += 1
        testlen = entlen - extended
        if testlen not in (6, 10, 12, 13, 14, 18) or pos + entlen > size:
            pos += entlen
            continue
        e = data[pos:pos + entlen]
        pos += entlen
        if extended:
            shp = e[2] + 256 * e[3]
            frm = e[4]
            rest = e[1:]  # Exult steps its pointer one byte on, so short-form offsets apply to this
        else:
            shp = e[2] + 256 * (e[3] & 3)
            frm = e[3] >> 2
            rest = e
        o = (shp, frm, e[0] & 15, e[1] & 15)
        cls = tfa[shp].shape_class if 0 <= shp < len(tfa) else 0
        is_container = False
        if cls != TFA_CLASS_HATCHABLE and testlen in (12, 13):
            is_container = bool(rest[4] + 256 * rest[5])
        if depth == 0:
            yield (o[0], o[1], (sx * 16 + (e[0] >> 4)) * 16 + o[2], (sy * 16 + (e[1] >> 4)) * 16 + o[3])
        if is_container:
            depth += 1


def read_initial_ireg(src: Static, tfa: List[Tfa]) -> Iterator[Obj]:
    """Movable objects of a new game: the u7iregNN entries of INITGAME.DAT."""
    p = src.find("INITGAME.DAT")
    if p is None:
        return
    data = p.read_bytes()
    files: Dict[int, bytes] = {}
    if data[:2] == b"PK":  # a zip savegame, as a mod's initgame.dat is
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for info in z.infolist():
                m = re.fullmatch(r"u7ireg([0-9a-f]{2})", Path(info.filename).name.lower())
                if m:
                    files[int(m.group(1), 16)] = z.read(info)
    else:  # a flex: each entry is a 13-byte file name, then the file
        for i in range(struct.unpack_from("<I", data, 0x54)[0]):
            off, length = struct.unpack_from("<II", data, 0x80 + 8 * i)
            if length <= 13:
                continue
            m = re.fullmatch(rb"u7ireg([0-9a-f]{2})", data[off:off + 13].split(b"\0")[0].lower())
            if m:
                files[int(m.group(1), 16)] = data[off + 13:off + length]
    for ss in sorted(files):
        yield from read_ireg_file(files[ss], ss % MAP_SUPERCHUNKS, ss // MAP_SUPERCHUNKS, tfa)


# ----------------------------------------------------------------------------- towns
@dataclass(frozen=True)
class Place:
    name: str
    x0: int
    y0: int
    x1: int
    y1: int

    def has(self, x: int, y: int) -> bool:
        return self.x0 <= x <= self.x1 and self.y0 <= y <= self.y1


# The first four are the boxes of location_ids.uc (quest_places.txt "region" rows), which
# sir-ask reads; used if that file is not at hand.  The Ice Plains box is ours (a block round the
# Gwani village, the ice tongue and Hazard's lair, all above the seasons.txt frost line).
DEFAULT_PLACES = [
    Place("Monitor", 672, 2432, 1136, 2800),
    Place("Fawn", 858, 1533, 1187, 2007),
    Place("Moonshade", 2100, 1723, 2494, 2126),
    Place("Sleeping Bull", 1168, 2144, 1328, 2288),
    Place("Ice Plains", 800, 380, 1400, 1000),
]
WANTED_PLACES = ("Monitor", "Fawn", "Moonshade", "Sleeping Bull", "Ice Plains")


def read_places(quest_places: Optional[Path]) -> List[Place]:
    """Town boxes: 'region NAME | x0 | y0 | x1 | y1 | ...' rows of quest_places.txt, then ours."""
    found: Dict[str, Place] = {}
    if quest_places and Path(quest_places).is_file():
        for line in Path(quest_places).read_text(encoding="utf-8").splitlines():
            if not line.startswith("region "):
                continue
            f = [c.strip() for c in line[len("region "):].split("|")]
            if len(f) >= 5 and f[0] in WANTED_PLACES:
                found[f[0]] = Place(f[0], int(f[1]), int(f[2]), int(f[3]), int(f[4]))
    return [found.get(p.name, p) for p in DEFAULT_PLACES]


@dataclass
class TownShapes:
    """What stands in a place: how many of each (shape, frame)."""

    place: Place
    counts: Counter = field(default_factory=Counter)

    def shapes(self) -> Set[int]:
        return {s for s, _ in self.counts}


def survey(objs: Iterable[Obj], places: List[Place]) -> Dict[str, TownShapes]:
    towns = {p.name: TownShapes(p) for p in places}
    for shp, frm, x, y in objs:
        for p in places:
            if p.has(x, y):
                towns[p.name].counts[(shp, frm)] += 1
    return towns


def survey_game(src: Static, places: List[Place]) -> Dict[str, TownShapes]:
    tfa = read_tfa(src)

    def everything() -> Iterator[Obj]:
        yield from read_ground(src)
        yield from read_ifix(src)
        yield from read_initial_ireg(src, tfa)

    return survey(everything(), places)


# ----------------------------------------------------------------------------- our tables
def read_shaded_light(path: Path) -> Dict[Tuple[int, int], Tuple[str, List[Optional[int]]]]:
    """Rows of shaded_light.txt: (shape, frame) -> (section, fields after the frame).

    Fields: radius, brightness, red, green, blue, height, flags (None where left blank).
    """
    rows: Dict[Tuple[int, int], Tuple[str, List[Optional[int]]]] = {}
    section = ""
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("%%section"):
            section = s.split()[1]
            continue
        if s.startswith("%%endsection"):
            section = ""
            continue
        if not s.startswith(":") or section not in ("lights", "glows"):
            continue
        parts = s[1:].split("/")
        if len(parts) < 2:
            continue
        vals: List[Optional[int]] = [int(p) if p.strip() else None for p in parts]
        rows[(vals[0] or 0, vals[1] if vals[1] is not None else -1)] = (section, vals[2:])
    return rows


def read_light_data(path: Path) -> Dict[Tuple[int, int], int]:
    """The light_data section of shape_info.txt: (shape, frame) -> brightness (frame -1 = all)."""
    out: Dict[Tuple[int, int], int] = {}
    on = False
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("%%section"):
            on = s.split()[1] == "light_data"
            continue
        if s.startswith("%%endsection"):
            on = False
            continue
        if on and s.startswith(":"):
            p = s[1:].split("/")
            if len(p) >= 3:
                out[(int(p[0]), int(p[1]))] = int(p[2])
    return out


def read_environment(path: Optional[Path]) -> Dict[Tuple[int, int], str]:
    """'material CLASS SHAPE FRAME' rows of environment.txt: (shape, frame) -> class (frame -1 = *)."""
    out: Dict[Tuple[int, int], str] = {}
    if path is None or not Path(path).is_file():
        return out
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        f = line.split("#")[0].split()
        if len(f) >= 4 and f[0] == "material":
            out[(int(f[2]), -1 if f[3] == "*" else int(f[3]))] = f[1]
    return out


# ----------------------------------------------------------------------------- hd_lights.txt
# What the checker needs of a [si] section: which shapes have which kind of row.
HD_SHAPE_LISTS = ("smoke", "hearth", "fire", "glass", "gold", "dusty", "bare", "dusted", "laden", "daylight",
                  "shut", "joined", "flat", "surf", "dunes", "paved", "fountain", "sunlit", "hide", "swarm",
                  "sway", "dragon", "drake", "solid_shade", "unlit", "rock_flats", "ships", "street_lights")


def strip_comment(line: str) -> str:
    """Drop a comment as the port's loader does: '#' at the start of the line or followed by a space.

    (Colours such as #ffb060 also start with '#'.)
    """
    first = len(line) - len(line.lstrip(" \t"))
    for i, ch in enumerate(line):
        if ch == "#" and (first == i or i + 1 == len(line) or line[i + 1].isspace()):
            return line[:i]
    return line


@dataclass
class HdRows:
    materials: Dict[Tuple[int, int], str] = field(default_factory=dict)
    lights: Dict[int, List[Tuple[int, str]]] = field(default_factory=dict)
    magic: Set[int] = field(default_factory=set)
    windows: Set[int] = field(default_factory=set)
    lists: Dict[str, Set[int]] = field(default_factory=dict)
    name_words: Dict[str, List[str]] = field(default_factory=dict)
    rivers: int = 0
    auto_rows: int = 0
    hand_rows: int = 0
    rows: int = 0


def parse_hd_section(text: str, section: str = "[si]") -> HdRows:
    """Parse the rows of one [section] of an hd_lights.txt the way the port's loader reads them."""
    rows = HdRows()
    on = False
    for line in text.splitlines():
        body = strip_comment(line).split()
        if not body:
            continue
        cmd = body[0]
        if cmd.startswith("["):
            on = cmd.lower() == section
            continue
        if not on:
            continue
        rows.rows += 1
        if "# auto:" in line:
            rows.auto_rows += 1
        elif "draft, to tune" in line:
            rows.hand_rows += 1
        try:
            if cmd == "material":
                shp, _, frm = body[1].partition(":")
                rows.materials[(int(shp), int(frm) if frm else -1)] = body[2]
            elif cmd == "light":
                frame = -1 if body[2] == "*" else int(body[2])
                rows.lights.setdefault(int(body[1]), []).append((frame, body[4]))
            elif cmd == "magic":
                rows.magic.add(int(body[1]))
            elif cmd == "window":
                rows.windows.add(int(body[1]))
            elif cmd == "river":
                rows.rivers += 1
            elif cmd in ("rounded", "stony", "roof"):
                rows.name_words.setdefault(cmd, []).extend(body[1:])
            elif cmd in HD_SHAPE_LISTS:
                rows.lists.setdefault(cmd, set()).update(int(t) for t in body[1:] if t.lstrip("-").isdigit())
        except (ValueError, IndexError):
            continue
    return rows
