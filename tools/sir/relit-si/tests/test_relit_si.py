"""Tests for gen_si_rows.py, check_si_rows.py and si_data.py.  No game files are needed: the game's
formats are built in a temporary folder.  Run: python3 -m pytest tools/sir/relit-si/tests"""
from __future__ import annotations

import io
import re
import struct
import sys
import zipfile
from pathlib import Path
from typing import Dict, List

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import check_si_rows as chk  # noqa: E402
import gen_si_rows as gen  # noqa: E402
import si_data as sd  # noqa: E402

REPO = HERE.parents[3]


# ----------------------------------------------------------------------------- builders
def make_flex(entries: List[bytes]) -> bytes:
    head = bytearray(0x80)
    head[:8] = b"Serpent "
    struct.pack_into("<I", head, 0x50, 0xFFFF1A00)
    struct.pack_into("<I", head, 0x54, len(entries))
    table = bytearray()
    off = 0x80 + 8 * len(entries)
    body = bytearray()
    for e in entries:
        table += struct.pack("<II", off + len(body), len(e))
        body += e
    return bytes(head) + bytes(table) + bytes(body)


def tfa_bytes(flags: Dict[int, tuple]) -> bytes:
    data = bytearray(3 * 1024 + 512)
    for shape, (b0, b1, b2) in flags.items():
        data[3 * shape:3 * shape + 3] = bytes((b0, b1, b2))
    return bytes(data)


@pytest.fixture()
def static_dir(tmp_path: Path) -> Path:
    d = tmp_path / "STATIC"
    d.mkdir()
    (d / "TFA.DAT").write_bytes(tfa_bytes({275: (0, 7, 0), 800: (8, 6, 0)}))  # 275 egg class, 800 container
    names = [b""] * 1024
    names[41], names[526], names[800] = b"grass\0", b"lit lamp\0", b"chest\0"
    (d / "TEXT.FLX").write_bytes(make_flex(names))
    (d / "U7MAP").write_bytes(bytes(12 * 12 * 256 * 2))
    chunks = bytearray(3072 * 512)
    struct.pack_into("<H", chunks, 0, 41 | (3 << 10))  # chunk 0, tile (0, 0): grass frame 3
    struct.pack_into("<H", chunks, 2, 12)  # tile (1, 0): void
    (d / "U7CHUNKS").write_bytes(bytes(chunks))
    ifix = [b""] * 256
    ifix[1] = bytes((0x34, 0x00, 526 & 255, (526 >> 8) | (2 << 2)))  # chunk (1, 0), tile (3, 4): lamp frame 2
    (d / "U7IFIX00").write_bytes(make_flex(ifix))
    ireg = bytearray()
    ireg += bytes((6, 0x25, 0x16, 41, 0, 0, 0))  # chunk (2, 1), tile (5, 6)? see below: shape 41 plain
    ireg = bytearray()
    ireg += bytes((6, 0x25, 0x16, 41 & 255, (41 >> 8) | (1 << 2), 0, 0))  # entlen 6: x, y, shape/frame, lift, quality
    ireg += bytes((12, 0x31, 0x12, 800 & 255, 800 >> 8, 5, 0, 0, 0, 0, 0, 0, 0))  # a chest holding something
    ireg += bytes((6, 0x00, 0x00, 41 & 255, 0, 0, 0))  # inside the chest: skipped
    ireg += bytes((0,))  # end of the chest
    ireg += bytes((6, 0x77, 0x77, 526 & 255, 526 >> 8, 0, 0))  # after the chest again
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("u7ireg00", bytes(ireg))
    (d / "INITGAME.DAT").write_bytes(buf.getvalue())
    return d


# ----------------------------------------------------------------------------- si_data
def test_flex_roundtrip():
    assert sd.flex_entries(make_flex([b"ab", b"", b"xyz"])) == [b"ab", b"", b"xyz"]


def test_tfa_flags():
    t = sd.Tfa(0b00011100, 0b10100111, 0b01000010)
    assert t.animated and t.solid and t.water
    assert t.shape_class == 7 and t.door and t.transparent
    assert t.light_source and t.xtiles == 3 and t.ytiles == 1


def test_names_and_ground_and_ifix(static_dir: Path):
    src = sd.Static(static_dir)
    assert sd.read_names(src)[526] == "lit lamp"
    ground = list(sd.read_ground(src))
    assert (41, 3, 0, 0) in ground and (12, 0, 1, 0) in ground
    assert len(ground) == 144 * 256 * 256
    assert (526, 2, 16 + 3, 4) in list(sd.read_ifix(src))  # chunk x 1 -> tile 16 + 3


def test_ireg_skips_container_contents(static_dir: Path):
    src = sd.Static(static_dir)
    objs = list(sd.read_initial_ireg(src, sd.read_tfa(src)))
    assert (41, 1, 2 * 16 + 5, 1 * 16 + 6) in objs
    assert (800, 0, 3 * 16 + 1, 1 * 16 + 2) in objs
    assert (526, 0, 7 * 16 + 7, 7 * 16 + 7) in objs
    assert (41, 0, 0, 0) not in objs  # the chest's contents are not on the map


def test_patch_folder_overrides_static(static_dir: Path, tmp_path: Path):
    patch = tmp_path / "patch"
    patch.mkdir()
    (patch / "tfa.dat").write_bytes(tfa_bytes({41: (0x10, 0, 0)}))
    src = sd.Static(static_dir, patch)
    assert sd.read_tfa(src)[41].water
    assert not sd.read_tfa(sd.Static(static_dir))[41].water


def test_survey_by_place():
    places = [sd.Place("A", 0, 0, 9, 9), sd.Place("B", 5, 5, 20, 20)]
    towns = sd.survey([(1, 0, 1, 1), (2, 0, 6, 6), (3, 0, 30, 30)], places)
    assert towns["A"].shapes() == {1, 2} and towns["B"].shapes() == {2}


def test_read_places_from_quest_places(tmp_path: Path):
    qp = tmp_path / "qp.txt"
    qp.write_text("region Monitor | 1 | 2 | 3 | 4 | 0 | 0 | x\nregion Elsewhere | 1 | 1 | 1 | 1\n")
    got = {p.name: p for p in sd.read_places(qp)}
    assert got["Monitor"] == sd.Place("Monitor", 1, 2, 3, 4)
    assert got["Fawn"].x0 == 858 and "Elsewhere" not in got and "Ice Plains" in got


def test_parse_hd_section_counts_and_kinds():
    text = "\n".join([
        "[bg]", "material 5 water", "[si]", "material 7 forest   # auto: x", "material 8:1 cave # draft, to tune",
        "light 526 * - #ffc474 0.0 0.85 # auto: y", "magic 160 own 3 portal", "window 438 *", "river 0 5 9 1 1 2 2",
        "surf 612 613", "roof roof", "# comment", ""])
    r = sd.parse_hd_section(text)
    assert r.materials == {(7, -1): "forest", (8, 1): "cave"}
    assert r.lights == {526: [(-1, "#ffc474")]} and r.magic == {160} and r.windows == {438}
    assert r.lists["surf"] == {612, 613} and r.name_words["roof"] == ["roof"] and r.rivers == 1
    assert (r.auto_rows, r.hand_rows) == (2, 1)
    assert 5 not in {s for s, _ in r.materials}


# ----------------------------------------------------------------------------- generator
def inputs(names: Dict[int, str], tfa: Dict[int, tuple] = None, light_data=None, shaded=None, env=None, env_windows=None):
    table = [sd.Tfa(0, 0, 0)] * 1024
    for s, v in (tfa or {}).items():
        table[s] = sd.Tfa(*v)
    return gen.Inputs(names=names, tfa=table, light_data=light_data or {}, shaded=shaded or {}, env=env or {},
                      env_windows=env_windows or {})


def test_material_environment_class_beats_name():
    inp = inputs({41: "grass"}, env={(41, -1): "stone"})
    assert gen.material_kind(inp, 41) == ("solid", "class stone")
    assert gen.material_kind(inputs({41: "grass"}), 41)[0] == "grass"


def test_material_environment_class_with_no_relit_kind_gives_no_row():
    assert gen.material_kind(inputs({31: "snow"}, env={(31, -1): "snow"}), 31) == (None, "")


def test_material_by_flag_and_name():
    inp = inputs({0: "water", 2: "", 181: "tree", 189: "floor", 18: "tile", 48: "ethereal void", 279: "cavern", 306: "evergreen",
                  309: "fallen tree", 10: "sand"},
                 tfa={0: (0x18, 0, 0), 2: (0x18, 0, 0), 181: (0xE8, 0, 0), 189: (0, 14, 0), 306: (0xE8, 0, 0), 309: (0x48, 0, 0)})
    assert gen.material_kind(inp, 0)[0] == "water"
    assert gen.material_kind(inp, 2) == ("water", "flag water")
    assert gen.material_kind(inp, 181)[0] == "forest"
    assert gen.material_kind(inp, 309)[0] is None  # a fallen tree is not a forest tree
    assert gen.material_kind(inp, 189)[0] == "polished"
    assert gen.material_kind(inp, 18)[0] == "polished"
    assert gen.material_kind(inp, 48)[0] == "void"
    assert gen.material_kind(inp, 279)[0] == "cave"
    assert gen.material_kind(inp, 10)[0] == "sand"


def test_relit_brightness_scale():
    assert gen.relit_brightness(None, 0, 7) == "-"
    assert gen.relit_brightness(120, 0, 7) == "7"
    assert gen.relit_brightness(60, 0, 1) == "1"
    assert gen.relit_brightness(10, 0, 1) == "1"  # never below a candle unless the row is off
    assert gen.relit_brightness(120, 2, 7) == "0"
    assert gen.relit_brightness(900, 0, 7) == "10"


def test_light_rows_from_light_data_and_shaded_rows():
    inp = inputs(
        {526: "lit lamp", 701: "lit torch", 739: "firepit", 864: "moongate"},
        tfa={526: (0, 0, 0x40), 701: (0, 0, 0x40), 739: (0, 0, 0x40)},
        light_data={(526, -1): 7, (701, -1): 5, (739, 0): 0, (739, 2): 4, (864, -1): 1},
        shaded={(701, -1): ("lights", [None, 160, 255, 154, 69, 2, 0]), (739, 2): ("lights", []),
                (864, -1): ("lights", [7, 150, 255, 100, 90, 3, 4])})
    rows = {r.text: r for r in gen.light_rows(inp)}
    assert "light 526 * - #ffc474 0.0 0.85" in rows  # a lamp: by name, game's brightness
    assert "light 701 * 6 #ff9a45 1.0 0.80" not in rows
    torch = [t for t in rows if t.startswith("light 701")][0]
    assert torch.split()[3] == "11" or torch.split()[3] == "10"  # 160% -> 11 clamped to 10
    assert any(t.startswith("light 739 0 0 ") for t in rows)  # the burnt-out frame switches off
    assert any(t.startswith("light 739 2 - ") for t in rows)
    assert not any(t.startswith("light 864") for t in rows)  # a moongate is a magic row
    assert all("light row 526/-1" in r.why or "light_data" in r.why or "light row" in r.why for r in rows.values())


def test_magic_rows_glows_and_moongate_and_gear():
    inp = inputs({450: "orb", 864: "moongate", 768: "energy field", 547: "magic sword"},
                 shaded={(450, -1): ("glows", [4, 105, 150, 195, 255, 3]), (864, -1): ("lights", [7, 150, 255, 100, 90, 3, 4]),
                         (768, -1): ("glows", [4, 115, 150, 195, 255, 2])})
    texts = [r.text for r in gen.magic_rows(inp)]
    assert "magic 450 #96c3ff 2" in texts
    assert "magic 864 own 3 portal" in texts
    assert "magic 768 #96c3ff 3 energy" in texts
    assert "magic 547 #9ec8ff 1" in texts


def test_listed_rows_fold_ships_and_street_lights():
    inp = inputs({199: "mast", 248: "prow", 526: "lit lamp", 825: "fire", 612: "surf", 306: "evergreen"},
                 tfa={612: (0x10, 0, 0)})
    texts = [r.text for r in gen.listed_rows(inp)]
    assert "ships 199 248" in texts
    assert "street_lights 526 825" in texts
    assert "surf 612" in texts and "laden 306" in texts
    assert "rock_flats 48 12" in texts


def test_every_auto_row_says_where_it_came_from():
    inp = inputs({526: "lit lamp", 612: "surf", 41: "grass"}, light_data={(526, -1): 7}, tfa={612: (0x18, 0, 0)})
    lines = [ln for ln in gen.build_auto(inp) if ln and not ln.startswith("#")]
    assert lines and all("# auto:" in ln for ln in lines)


def test_env_window_rows_keep_only_window_like_names():
    inp = inputs({158: "wall", 438: "window", 508: "hammer"}, env_windows={158: [1, 2], 438: [], 508: []})
    texts = [r.text for r in gen.env_window_rows(inp)]
    assert "window 158 1,2" in texts and "daylight_frames 158 1,2" in texts
    assert "window 438 *" in texts and "daylight 438" in texts
    assert not any("508" in t for t in texts)


def test_rerun_is_stable_and_keeps_the_hand_block(tmp_path: Path):
    inp = inputs({526: "lit lamp"}, light_data={(526, -1): 7})
    seed = tmp_path / "seed.txt"
    seed.write_text("magic 160 own 3 portal   # draft, to tune: gate\n")
    out = tmp_path / "hd.txt"
    first = gen.compose(gen.build_auto(inp), gen.read_hand_block(out, seed))
    out.write_text(first)
    # A tuner edits the hand block in the output; the next run keeps it.
    out.write_text(first.replace("draft, to tune: gate", "tuned by eye"))
    second = gen.compose(gen.build_auto(inp), gen.read_hand_block(out, seed))
    assert "tuned by eye" in second and "draft, to tune: gate" not in second
    third = gen.compose(gen.build_auto(inp), gen.read_hand_block(out, seed))
    assert second == third
    # A new auto result replaces only the auto block.
    inp2 = inputs({526: "lit lamp", 701: "lit torch"}, light_data={(526, -1): 7, (701, -1): 5})
    fourth = gen.compose(gen.build_auto(inp2), gen.read_hand_block(out, seed))
    assert "light 701" in fourth and "tuned by eye" in fourth


def test_merge_section_replaces_only_si():
    base = "# head\n[bg]\nmaterial 1 water\n[si]\nrounded tree\n[xx]\nmaterial 2 cave\n"
    merged = gen.merge_section(base, "[si]\nmaterial 9 sand\n")
    r_si = sd.parse_hd_section(merged, "[si]")
    assert r_si.materials == {(9, -1): "sand"}
    assert sd.parse_hd_section(merged, "[bg]").materials == {(1, -1): "water"}
    assert sd.parse_hd_section(merged, "[xx]").materials == {(2, -1): "cave"}
    assert "rounded tree" not in merged


# ----------------------------------------------------------------------------- the data file in the repo
ROW_FORMS = {
    "material": r"material \d+(:\d+)? (solid|rounded|stone|roof|water|swamp|forest|grass|sand|track|void|polished|cave)",
    "light": r"light \d+ (\*|\d+) (-|\d+) #[0-9a-fA-F]{6} \d+(\.\d+)? \d+(\.\d+)?",
    "magic": r"magic \d+ (own|#[0-9a-fA-F]{6}) [1-3]( (aura|portal|energy|poison|sleep|rift))?",
    "window": r"window \d+ (\*|\d+(,\d+)*)",
    "daylight_frames": r"daylight_frames \d+ \d+(,\d+)*",
    "river": r"river \d+ \d+ \d+( \d+ \d+){2,}",
}
LIST_ROWS = set(sd.HD_SHAPE_LISTS) - {"unlit"} | {"unlit"}
OTHER_ROWS = {"rounded", "stony", "roof", "star_flat", "calendar", "moons", "sky", "palettes", "shore"}


def real_rows() -> List[str]:
    text = (REPO / "data/si/hd_lights.txt").read_text(encoding="utf-8")
    return [ln for ln in text.splitlines() if ln.strip() and not ln.lstrip().startswith("#")]


def test_data_file_rows_are_in_the_loaders_format():
    for ln in real_rows():
        body = " ".join(sd.strip_comment(ln).split())
        cmd = body.split()[0]
        if cmd == "[si]":
            continue
        if cmd in ROW_FORMS:
            assert re.fullmatch(ROW_FORMS[cmd], body), ln
        elif cmd in LIST_ROWS or cmd in OTHER_ROWS:
            for tok in body.split()[1:]:
                if cmd in ("rounded", "stony", "roof"):
                    assert tok.isalpha(), ln
                else:
                    assert tok.isdigit(), ln
                    assert int(tok) < 1024 or cmd == "star_flat", ln
        else:
            pytest.fail(f"a row type the loader does not know: {ln}")


def test_data_file_every_row_is_tagged_auto_or_hand():
    for ln in real_rows():
        if ln.strip() == "[si]":
            continue
        assert "# auto:" in ln or "draft, to tune" in ln or "tuned" in ln, ln


def test_data_file_shapes_are_in_range_and_not_doubled():
    rows = sd.parse_hd_section((REPO / "data/si/hd_lights.txt").read_text(encoding="utf-8"))
    for (shape, _f) in rows.materials:
        assert 0 <= shape < 1024
    text = (REPO / "data/si/hd_lights.txt").read_text(encoding="utf-8").splitlines()
    seen: Dict[str, str] = {}
    for ln in text:
        body = sd.strip_comment(ln).split()
        if len(body) >= 2 and body[0] in ("material", "magic"):
            key = f"{body[0]} {body[1]}"
            assert key not in seen, f"{key} is in the file twice: {seen[key]!r} and {ln!r}"
            seen[key] = ln


def test_data_file_is_the_auto_block_plus_a_hand_block():
    lines = (REPO / "data/si/hd_lights.txt").read_text(encoding="utf-8").splitlines()
    assert lines[0] == "[si]"
    assert gen.AUTO_BEGIN in lines and gen.AUTO_END in lines
    assert lines.index(gen.AUTO_BEGIN) < lines.index(gen.AUTO_END)
    after = lines[lines.index(gen.AUTO_END) + 1:]
    assert all("# auto:" not in ln for ln in after)  # hand rows below the marker
    before = lines[lines.index(gen.AUTO_BEGIN) + 1:lines.index(gen.AUTO_END)]
    assert all("draft, to tune" not in ln for ln in before)


def test_hand_seed_rows_all_say_draft():
    for ln in (HERE.parent / "hand_rows.txt").read_text(encoding="utf-8").splitlines():
        if ln.strip() and not ln.lstrip().startswith("#"):
            assert "draft, to tune" in ln, ln


# ----------------------------------------------------------------------------- checker
def toy():
    tfa = [sd.Tfa(0, 0, 0)] * 1024
    tfa = list(tfa)
    tfa[41] = sd.Tfa(0, 0, 0)  # grass, terrain class 0
    tfa[300] = sd.Tfa(0, 0, 0)  # a wall
    tfa[301] = sd.Tfa(0, 0, 0)  # a thing with no row and no obvious kind
    tfa[526] = sd.Tfa(0, 4, 0x40)  # a lamp (light flag)
    tfa[701] = sd.Tfa(0, 2, 0x40)  # a torch
    tfa[640] = sd.Tfa(0, 5, 0)  # an item
    names = {41: "grass", 300: "wall", 301: "mystery", 526: "lit lamp", 701: "lit torch", 640: "sword", 5: "tree"}
    tfa[5] = sd.Tfa(0, 0, 0)
    rows = sd.parse_hd_section("[si]\nmaterial 41 grass  # auto: x\nlight 526 * - #ffc474 0.0 0.85\nrounded tree\n")
    towns = {"T": sd.TownShapes(sd.Place("T", 0, 0, 1, 1))}
    for s in (41, 300, 301, 526, 701, 640, 5):
        towns["T"].counts[(s, 0)] = 3
    return towns, names, tfa, rows


def test_checker_counts():
    towns, names, tfa, rows = toy()
    rep = chk.analyse(towns, names, tfa, rows, light_data={}, shaded_shapes=set(), default_rows=0)[0]
    assert rep.shapes == 7
    assert rep.with_row == 3  # grass (material), lamp (light), tree (name word)
    assert rep.terrain == 4 + 0 + 0 + 0 or rep.terrain >= 4
    assert 301 in rep.no_material  # open
    assert 300 not in rep.no_material  # a wall is a plain solid by design
    assert rep.by_design == 1
    assert rep.lights == 2 and rep.no_light == [701]
    assert 0 < rep.classified_share < 1


def test_checker_name_word_matches_plurals_like_the_loader():
    words = {"rounded": ["tree", "bush"], "roof": ["roof"]}
    assert chk.name_word_material("tile roofs", words) == "roof"
    assert chk.name_word_material("maple tree", words) == "rounded"
    assert chk.name_word_material("treehouse", words) is None


def test_checker_table_has_one_line_per_town_and_percentages():
    towns, names, tfa, rows = toy()
    reps = chk.analyse(towns, names, tfa, rows, {}, set(), 0)
    table = chk.format_table(reps)
    assert table.count("\n") == 2 and table.splitlines()[2].startswith("T")
    assert "%" in table.splitlines()[2]
    detail = chk.format_detail(reps, names, tfa)
    assert "mystery" in detail and "lit torch" in detail


def test_checker_magic_counts_as_a_light_row():
    towns, names, tfa, rows = toy()
    rows.magic.add(701)
    rep = chk.analyse(towns, names, tfa, rows, {}, set(), 0)[0]
    assert rep.no_light == []


def test_strip_comment_keeps_colours_like_the_loader():
    assert sd.strip_comment("light 1 * - #ffc474 0 0.5  # note").split() == "light 1 * - #ffc474 0 0.5".split()
    assert sd.strip_comment("# whole line") == ""
    assert sd.strip_comment("magic 1 #aabbcc 2").split()[2] == "#aabbcc"
    assert sd.strip_comment("x #") == "x "
