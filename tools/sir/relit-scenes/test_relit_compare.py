#!/usr/bin/env python3
"""Synthetic tests for relit_compare.py (standard library only). Run: python3 test_relit_compare.py"""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import relit_compare as rc  # noqa: E402

W, H = 32, 24


def half(v: float) -> bytes:
    return struct.pack("<e", v)


def make_dump(root: Path, name: str, tweak=None) -> Path:
    """A small synthetic dump with one item of each kind; tweak(dict of name -> bytes) edits it before writing."""
    files = {
        "index": bytes((x * 7 + y) & 255 for y in range(H) for x in range(W)),
        "surface_plane": bytes((x + y * 3 + c) & 255 for y in range(H) for x in range(W) for c in range(4)),
        "palette_live": bytes(range(256)) * 3,
        "uniform_block0": struct.pack("<16f", *[float(i) + 0.5 for i in range(16)]),
        "occlusion0": bytes((x * 5 + y * 2 + c * 11) & 255 for y in range(H) for x in range(W) for c in range(4)),
        "lit": b"".join(half(0.25 + 0.01 * ((x + y) % 50)) for y in range(H) for x in range(W) for _ in range(4)),
    }
    if tweak:
        tweak(files)
    final_pixels = files.pop("final_pixels", None)
    fmts = {"index": ("R8", W, H), "surface_plane": ("RGBA8", W, H), "palette_live": ("RGB8", 256, 1),
            "uniform_block0": ("std140", 0, 0), "occlusion0": ("SDL_PIXELFORMAT_ABGR8888", W, H),
            "lit": ("SDL_PIXELFORMAT_RGBA64_FLOAT", W, H), "uniform_block2": ("std140", 0, 0)}
    d = root / name / "dump"
    d.mkdir(parents=True)
    lines = ["# relit capture manifest v1", "clock_ms\t10000", "seed\t12345"]
    for n, data in files.items():
        (d / f"{n}.bin").write_bytes(data)
        f, w, h = fmts[n]
        lines.append(f"{n}\t{n}.bin\t{len(data)}\t{w}\t{h}\t{f}\t{rc_hash(data)}")
    pix = bytes((x * 8 + y * 4 + c * 20) & 255 for y in range(H) for x in range(W) for c in range(3))
    if final_pixels is not None:
        pix = final_pixels
    rc.write_png(d / "final.png", W, H, 3, pix)
    png = (d / "final.png").read_bytes()
    lines.append(f"final\tfinal.png\t{len(png)}\t0\t0\tpng\t{rc_hash(png)}")
    (d / "manifest.txt").write_text("\n".join(lines) + "\n")
    return d


def rc_hash(b: bytes) -> str:
    h = 0xCBF29CE484222325
    for x in b:
        h = ((h ^ x) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def compare(tmp: Path, tweak, cfg_user=None, name="scene__2300__960x600"):
    ref, tst = tmp / "ref", tmp / "tst"
    make_dump(ref, name)
    make_dump(tst, name, tweak)
    cfgfile = None
    if cfg_user is not None:
        cfgfile = tmp / "thr.json"
        cfgfile.write_text(json.dumps(cfg_user))
    cfg = rc.load_config(cfgfile)
    results, only = rc.run_compare(ref, tst, cfg)
    assert not only
    return results[0]["judge"]


class Tests(unittest.TestCase):
    def run_case(self, tweak, cfg_user=None):
        with tempfile.TemporaryDirectory() as t:
            return compare(Path(t), tweak, cfg_user)

    def test_identical_passes(self):
        j = self.run_case(None)
        self.assertEqual(j["layers"], {"L1": "pass", "L2": "pass", "L3": "pass"})
        self.assertIsNone(j["first_fail"])

    def test_l1_plane_one_byte_fails_l1_first(self):
        def tw(f):
            b = bytearray(f["surface_plane"]); b[100] ^= 1; f["surface_plane"] = bytes(b)
            o = bytearray(f["occlusion0"]); o[0] ^= 100; f["occlusion0"] = bytes(o)
        j = self.run_case(tw)
        self.assertEqual(j["first_fail"], "L1")
        self.assertEqual(j["layers"]["L2"], "fail")
        self.assertEqual(j["layers"]["L3"], "pass")  # passes L3 but fails L1/L2: still a failure

    def test_uniform_clock_field_masked(self):
        def tw(f):
            u = list(struct.unpack("<16f", f["uniform_block0"])); u[2] += 5.0
            f["uniform_block0"] = struct.pack("<16f", *u)
        self.assertEqual(self.run_case(tw)["layers"]["L1"], "pass")

    def test_uniform_other_field_fails(self):
        def tw(f):
            u = list(struct.unpack("<16f", f["uniform_block0"])); u[3] *= 1.001
            f["uniform_block0"] = struct.pack("<16f", *u)
        j = self.run_case(tw)
        self.assertEqual(j["first_fail"], "L1")

    def test_uniform_tiny_difference_passes(self):
        def tw(f):
            u = list(struct.unpack("<16f", f["uniform_block0"])); u[3] *= 1.0000001
            f["uniform_block0"] = struct.pack("<16f", *u)
        self.assertEqual(self.run_case(tw)["layers"]["L1"], "pass")

    def test_rgba8_within_two_levels_passes(self):
        def tw(f):
            f["occlusion0"] = bytes(min(255, v + 2) for v in f["occlusion0"])
        self.assertEqual(self.run_case(tw)["layers"]["L2"], "pass")

    def test_rgba8_three_levels_everywhere_fails(self):
        def tw(f):
            f["occlusion0"] = bytes(min(255, v + 3) for v in f["occlusion0"])
        j = self.run_case(tw)
        self.assertEqual(j["layers"]["L2"], "fail")
        self.assertEqual(j["first_fail"], "L2")

    def test_rgba8_max_error_over_8_fails(self):
        def tw(f):
            o = bytearray(f["occlusion0"]); o[7] = (o[7] + 20) & 255; f["occlusion0"] = bytes(o)
        j = self.run_case(tw)  # one texel in 768 is 0.13% > 0.1% anyway; also max_err 20 > 8
        self.assertEqual(j["layers"]["L2"], "fail")
        self.assertTrue(any(f[2] == "max_err" for f in j["fails"]))

    def test_float_target_rel_1e3(self):
        def small(f):
            vals = struct.unpack(f"<{len(f['lit']) // 2}e", f["lit"])
            f["lit"] = struct.pack(f"<{len(vals)}e", *[v * 1.0004 for v in vals])
        def big(f):
            vals = struct.unpack(f"<{len(f['lit']) // 2}e", f["lit"])
            f["lit"] = struct.pack(f"<{len(vals)}e", *[v * 1.02 for v in vals])
        self.assertEqual(self.run_case(small)["layers"]["L2"], "pass")
        self.assertEqual(self.run_case(big)["layers"]["L2"], "fail")

    def test_final_small_noise_passes_and_large_fails(self):
        base = bytes((x * 8 + y * 4 + c * 20) & 255 for y in range(H) for x in range(W) for c in range(3))
        near = {"final_pixels": bytes(min(255, v + 1) if i % 4 == 0 else v for i, v in enumerate(base))}  # MAE 0.25
        far = {"final_pixels": bytes(min(255, v + 30) for v in base)}
        self.assertEqual(self.run_case(lambda f: f.update(near))["layers"]["L3"], "pass")
        j = self.run_case(lambda f: f.update(far))
        self.assertEqual(j["layers"]["L3"], "fail")

    def test_noise_floor_raises_threshold(self):
        def tw(f):
            o = bytearray(f["surface_plane"]); o[5] ^= 1; f["surface_plane"] = bytes(o)
        self.assertEqual(self.run_case(tw)["layers"]["L1"], "fail")
        noise = {"noise": {"scene__2300__960x600": {"surface_plane": {"diff_bytes": 1}}}}
        self.assertEqual(self.run_case(tw, noise)["layers"]["L1"], "pass")  # 3 x 1 differing bytes allowed
        wild = {"noise": {"*": {"surface_plane": {"diff_bytes": 1}}}}
        self.assertEqual(self.run_case(tw, wild)["layers"]["L1"], "pass")

    def test_skip_targets_leaves_a_skipped_pass_out(self):
        def tw(f):
            o = bytearray(f["occlusion0"]); o[0] ^= 100; o[1] ^= 100; f["occlusion0"] = bytes(o)
        self.assertEqual(self.run_case(tw)["layers"]["L2"], "fail")
        self.assertEqual(self.run_case(tw, {"skip_targets": ["occlusion0"]})["layers"]["L2"], "pass")
    def test_item_missing_in_one_run_fails(self):
        with tempfile.TemporaryDirectory() as t:
            tmp = Path(t)
            make_dump(tmp / "ref", "s__2300__960x600")
            d = make_dump(tmp / "tst", "s__2300__960x600")
            m = (d / "manifest.txt").read_text().splitlines()
            (d / "manifest.txt").write_text("\n".join(x for x in m if not x.startswith("lit\t")) + "\n")
            res, _ = rc.run_compare(tmp / "ref", tmp / "tst", rc.load_config(None))
            self.assertEqual(res[0]["judge"]["layers"]["L2"], "fail")

    def test_run_only_in_one_tree_is_reported(self):
        with tempfile.TemporaryDirectory() as t:
            tmp = Path(t)
            make_dump(tmp / "ref", "a__2300__960x600")
            make_dump(tmp / "tst", "b__2300__960x600")
            res, only = rc.run_compare(tmp / "ref", tmp / "tst", rc.load_config(None))
            self.assertEqual(len(only), 2)
            self.assertEqual(res, [])

    def test_cli_exit_codes_and_report(self):
        with tempfile.TemporaryDirectory() as t:
            tmp = Path(t)
            make_dump(tmp / "ref", "s__2300__960x600")
            make_dump(tmp / "same", "s__2300__960x600")
            def tw(f): f["index"] = bytes(255 - v for v in f["index"])
            make_dump(tmp / "bad", "s__2300__960x600", tw)
            out = tmp / "r.md"
            self.assertEqual(rc.main(["--ref", str(tmp / "ref"), "--test", str(tmp / "same"), "--out", str(out)]), 0)
            self.assertIn("| s__2300__960x600 | PASS | PASS | PASS |", out.read_text())
            self.assertEqual(rc.main(["--ref", str(tmp / "ref"), "--test", str(tmp / "bad"), "--out", str(out)]), 1)
            txt = out.read_text()
            self.assertIn("| FAIL |", txt)
            self.assertIn("index diff_bytes", txt)
            noise = tmp / "noise.json"
            rc.main(["--ref", str(tmp / "ref"), "--test", str(tmp / "bad"), "--write-noise", str(noise)])
            self.assertGreater(json.loads(noise.read_text())["noise"]["s__2300__960x600"]["index"]["diff_bytes"], 0)

    def test_actor_mask_hides_only_unmatched_walkers(self):
        # One walker in both (the party), one only in each run (a town NPC elsewhere): only the NPCs' boxes are masked.
        def block2(walkers):
            f = [0.0] * 600
            for i, w in enumerate(walkers):
                f[192 + 8 * i:192 + 8 * i + 8] = w
            return struct.pack(f"<{len(f)}f", *f)
        party = [20.0, 20.0, 0.0, 2.5, 0.0, 0.0, 0.0, 6.0]
        def ref_tw(f):
            f["uniform_block2"] = block2([party, [8.0, 8.0, 0.0, 2.5, 0.0, 0.0, 0.0, 4.0]])
        def tst_tw(npc_pixel):
            def tw(f):
                f["uniform_block2"] = block2([party, [8.0, 12.0, 0.0, 2.5, 0.0, 0.0, 0.0, 4.0]])
                b = bytearray(f["index"]); b[npc_pixel[1] * W + npc_pixel[0]] ^= 1; f["index"] = bytes(b)
            return tw
        for pixel, want, runs in (((6, 9), "pass", ["scene__"]), ((6, 9), "fail", []), ((19, 18), "fail", ["scene__"])):
            with tempfile.TemporaryDirectory() as t:
                tmp = Path(t)
                make_dump(tmp / "ref", "scene__2300__960x600", ref_tw)
                make_dump(tmp / "tst", "scene__2300__960x600", tst_tw(pixel))
                (tmp / "thr.json").write_text(json.dumps({"actor_mask": {"runs": runs, "margin": 2}}))
                results, _ = rc.run_compare(tmp / "ref", tmp / "tst", rc.load_config(tmp / "thr.json"))
                self.assertEqual(results[0]["judge"]["layers"]["L1"], want, (pixel, runs))
    def test_png_roundtrip_and_filters(self):
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "x.png"
            pix = bytes((x * 3 + y * 5 + c) & 255 for y in range(5) for x in range(7) for c in range(4))
            rc.write_png(p, 7, 5, 4, pix)
            self.assertEqual(rc.read_png(p), (7, 5, 4, pix))

    def test_ssim_identical_is_one(self):
        la = [float((i * 7) % 256) for i in range(W * H)]
        self.assertAlmostEqual(rc.ssim_blocks(la, la, W, H), 1.0, places=9)


if __name__ == "__main__":
    unittest.main(verbosity=2)
