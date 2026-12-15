#!/usr/bin/env python3
"""relit-port-scenarios.py: the results of relit-port-scenarios.ps1 (Relit port fallbacks and stock-unchanged proof).
  relit-port-scenarios.py <Out folder of relit-port-scenarios.ps1>
Fallback cases pass if the log has 'RELIT: fallback' and the screenshot is not one flat colour; the control case
(Relit on, nothing wrong) must not log it. Stock cases: our build's screenshot against the base build's, pixel for
pixel, beside two runs of the base (the noise between runs of one build). Pass: identical, or no further from the base
than the base's second run is (mean absolute error, and pixels more than 4 levels off). Exit 0 if all pass, 1 if not.
Standard library only (the PC's MSYS2 Python has no numpy).
"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent / "relit-scenes"))
import relit_compare as rc  # noqa: E402


def logged(case: Path, text: str) -> bool:
    out = case / "run.out"
    return out.is_file() and text in out.read_text(errors="replace")


def flat(png: Path) -> bool:
    w, h, ch, pix = rc.read_png(png)
    return len(set(pix[i:i + ch] for i in range(0, len(pix), ch * 97))) <= 2


def diff(a: Path, b: Path) -> dict:
    wa, ha, ca, pa = rc.read_png(a)
    wb, hb, cb, pb = rc.read_png(b)
    if (wa, ha, ca) != (wb, hb, cb):
        return {"same": False, "mae": float("inf"), "outside4": 1.0, "size": f"{wa}x{ha} vs {wb}x{hb}"}
    if pa == pb:
        return {"same": True, "mae": 0.0, "outside4": 0.0, "size": f"{wa}x{ha}"}
    m = rc.metric_final(a, b, 4)
    return {"same": False, "mae": m["mae"], "outside4": m["outside4"], "size": f"{wa}x{ha}"}


def main() -> int:
    root = Path(sys.argv[1])
    bad = 0
    print("| Case | Fallback logged | Shot drawn | Result |\n|---|---|---|---|")
    for case in sorted(p for p in root.iterdir() if p.is_dir() and (p.name.startswith("fallback-") or p.name == "relit-on-control")):
        fb = logged(case, "RELIT: fallback")
        shot = case / "shot.png"
        drawn = shot.is_file() and not flat(shot)
        ok = drawn and (fb if case.name != "relit-on-control" else not fb)
        bad += not ok
        print(f"| {case.name} | {'yes' if fb else 'no'} | {'yes' if drawn else 'no'} | {'PASS' if ok else 'FAIL'} |")
    print("\n| Scene | base vs base (2nd run) | base vs ours | Result |\n|---|---|---|---|")
    for b1 in sorted(root.glob("stock-*-base")):
        scene = b1.name[len("stock-"):-len("-base")]
        b2, ours = root / f"stock-{scene}-base2", root / f"stock-{scene}-ours"
        shots = [p / "shot.png" for p in (b1, b2, ours)]
        if not all(s.is_file() for s in shots):
            bad += 1
            print(f"| {scene} | missing shot | missing shot | FAIL |")
            continue
        noise, ours_d = diff(shots[0], shots[1]), diff(shots[0], shots[2])
        ok = ours_d["same"] or (ours_d["mae"] <= noise["mae"] and ours_d["outside4"] <= noise["outside4"])
        bad += not ok

        def show(d):
            return "identical" if d["same"] else f"MAE {d['mae']:.3f}, outside4 {d['outside4']:.4f}"
        print(f"| {scene} ({noise['size']}) | {show(noise)} | {show(ours_d)} | {'PASS' if ok else 'FAIL'} |")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
