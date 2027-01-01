#!/bin/sh
# Stock-unchanged proof of feature/full-body-conversation: run hires-bodies-off.mui with the base build and with
# this build (row off, the default; and row on with no hires_bodies.flx), then compare the screenshots and the classic conversation layer dumps.
# A shot passes when it matches within 100 pixels or within the spread between the two base runs (animated water). The base build needs the test-driver commands conv-show-face and conv-end-faces (test code only, no paint code).
#   tools/mui/tests/hires-bodies-off.sh BASE_WORKTREE    (the base worktree holds its own built ./exult)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
BASE=$(cd "${1:?base worktree}" && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/hires-bodies-off}
rm -rf "$OUT"
# base, this build with the row off, this build with the row on and no file; each twice (animated water).
# (A run's own patch folder holds no hires_bodies.flx: RUN is a fresh folder.)
for who in base mine base2 mine2 on on2; do
	# Each build runs with its own run.sh, so it reads its own data folder (this build's exult.flx carries the new strings).
	case $who in base*) E=$BASE ;; *) E=$ENGINE ;; esac
	case $who in on*) ROW=yes ;; *) ROW=no ;; esac
	BODY_ROW=$ROW RUN=$OUT/run-$who SHOTS=$OUT/$who EXULT_BIN=$E/exult sh "$E/tools/mui/tests/run.sh" "$HERE/hires-bodies-off.mui"
done
python3 - "$OUT" <<'PY'
import glob, os, sys
from PIL import Image
out = sys.argv[1]
NOISE = 100
def diff(a, b):
    if a.endswith(".excv"):
        return 0 if open(a, "rb").read() == open(b, "rb").read() else 1
    x, y = Image.open(a).convert("RGB"), Image.open(b).convert("RGB")
    if x.size != y.size:
        return 10 ** 9
    px, py = x.tobytes(), y.tobytes()
    return sum(1 for i in range(0, len(px), 3) if px[i:i + 3] != py[i:i + 3])
ok = True
names = sorted(os.path.basename(f) for f in glob.glob(os.path.join(out, "base", "off-*")))
for n in names:
    spread = diff(os.path.join(out, "base", n), os.path.join(out, "base2", n))
    for label, group in (("row off", ("mine", "mine2")), ("row on, no file", ("on", "on2"))):
        best = min(diff(os.path.join(out, b, n), os.path.join(out, m, n)) for b in ("base", "base2") for m in group)
        print(f"{n} ({label}): best base/this match {best} differ (base runs differ by {spread})")
        ok = ok and best <= (0 if n.endswith(".excv") else max(NOISE, spread))
print("STOCK-UNCHANGED", "PASS" if ok and names else "FAIL")
sys.exit(0 if ok and names else 1)
PY
