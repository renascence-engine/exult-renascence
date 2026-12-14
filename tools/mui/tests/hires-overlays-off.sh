#!/bin/sh
# Stock-unchanged proof of feature/hires-overlays: run hires-overlays-off.mui three times with the base build and
# three times with this build, then compare the shots over the shortcut bar (top) and the party display (bottom).
# The scenario stands in a still room, so base runs match each other; the proof is that for every shot some run of
# this build matches some run of the base to within NOISE pixels (the shimmering sextant). Headless, foreground.
#   tools/mui/tests/hires-overlays-off.sh BASE_WORKTREE    (the base worktree holds its own built ./exult)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
BASE=$(cd "${1:?base worktree}" && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/hires-overlays-off}
rm -rf "$OUT"
for who in base mine base2 mine2 base3 mine3; do
	case $who in base*) E=$BASE ;; *) E=$ENGINE ;; esac
	RUN=$OUT/run-$who SHOTS=$OUT/$who EXULT_BIN=$E/exult sh "$E/tools/mui/tests/run.sh" "$HERE/hires-overlays-off.mui"
done
python3 - "$OUT" <<'PY'
import glob, os, sys
from PIL import Image
out = sys.argv[1]
bases, mines = ("base", "base2", "base3"), ("mine", "mine2", "mine3")
regions = ((0, 0, 1280, 300), (0, 680, 1280, 800))
NOISE = 100
def load(d, n):
    return Image.open(os.path.join(out, d, "after", n)).convert("RGB")
def crops(d, n):
    im = load(d, n)
    return [im.crop(r).tobytes() for r in regions]
def differ(a, b):
    return sum(sum(1 for i in range(0, len(x), 3) if x[i:i + 3] != y[i:i + 3]) for x, y in zip(a, b))
ok = True
for f in sorted(glob.glob(os.path.join(out, "base", "after", "*.png"))):
    n = os.path.basename(f)
    B = {d: crops(d, n) for d in bases}
    M = {d: crops(d, n) for d in mines}
    best = min(differ(B[b], M[m]) for b in bases for m in mines)
    base_spread = max(differ(B[a], B[b]) for a in bases for b in bases)
    print(f"{n}: best base/this match {best} pixels differ (base runs differ by up to {base_spread})")
    ok = ok and best <= NOISE
print("STOCK-UNCHANGED", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
PY
