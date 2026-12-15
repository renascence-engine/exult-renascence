#!/usr/bin/env python3
"""relit-port-scenarios.py: the results of relit-port-scenarios.ps1 (Relit port fallbacks and stock-unchanged proof).
  relit-port-scenarios.py <Out folder of relit-port-scenarios.ps1>
Fallback cases pass if the log has 'RELIT: fallback' and the screenshot is not one flat colour; the control case
(Relit on, nothing wrong) must not log it. Stock cases: every run of our build against every run of the base build,
beside every pair of base runs (the noise between runs of one build). Pass: the largest ours-against-base mean
absolute error and share of pixels more than 4 levels off are no larger than the largest base-against-base ones (or
all identical). The places the frames differ are listed (clusters of differing pixels). Exit 0 if all pass, 1 if not.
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
    print("\n| Scene | runs | base vs base, worst | ours vs base, worst | Result |\n|---|---|---|---|---|")
    where = []
    scenes = sorted({p.name[len("stock-"):p.name.rindex("-")] for p in root.glob("stock-*-base*") if p.is_dir()})
    for scene in scenes:
        base = [p / "shot.png" for p in sorted(root.glob(f"stock-{scene}-base*")) if (p / "shot.png").is_file()]
        ours = [p / "shot.png" for p in sorted(root.glob(f"stock-{scene}-ours*")) if (p / "shot.png").is_file()]
        if len(base) < 2 or not ours:
            bad += 1
            print(f"| {scene} | {len(base)}+{len(ours)} | too few shots | | FAIL |")
            continue
        noise = [diff(a, b) for i, a in enumerate(base) for b in base[i + 1:]]
        cross = [diff(a, b) for a in base for b in ours]
        n_mae, n_out = max(d["mae"] for d in noise), max(d["outside4"] for d in noise)
        o_mae, o_out = max(d["mae"] for d in cross), max(d["outside4"] for d in cross)
        ok = all(d["same"] for d in cross) or (o_mae <= n_mae and o_out <= n_out)
        bad += not ok
        print(f"| {scene} | {len(base)} base, {len(ours)} ours | MAE {n_mae:.3f}, outside4 {n_out:.4f} | "
              f"MAE {o_mae:.3f}, outside4 {o_out:.4f} | {'PASS' if ok else 'FAIL'} |")
        for tag, a, b in (("base vs base", base[0], base[1]), ("ours vs base", base[0], ours[0])):
            where.append(f"- {scene}, {tag}: " + "; ".join(f"{c[0]} px at x {c[1]}-{c[2]} y {c[3]}-{c[4]}"
                                                         for c in clusters(a, b)[:6]))
    if where:
        print("\nWhere the frames differ (largest clusters):\n")
        print("\n".join(where))
    return 1 if bad else 0


def clusters(a: Path, b: Path) -> list:
    wa, ha, ca, pa = rc.read_png(a)
    wb, hb, cb, pb = rc.read_png(b)
    if (wa, ha, ca) != (wb, hb, cb):
        return []
    x = bytes(0 if pa[i:i + ca] == pb[i:i + ca] else 1 for i in range(0, len(pa), ca))
    return rc.diff_clusters(x, bytes(len(x)), wa)


if __name__ == "__main__":
    sys.exit(main())
