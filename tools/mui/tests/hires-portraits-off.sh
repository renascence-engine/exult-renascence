#!/bin/sh
# Stock-unchanged proof of feature/hires-conversation-portraits: run hires-portraits-off.mui with the base build and with
# this build (option off, the default), then compare the screenshots and the classic conversation layer dumps.
# A shot passes when it matches within 100 pixels or within the spread between the two base runs (animated water). The base build needs the test-driver commands conv-show-face and conv-end-faces (test code only, no paint code).
#   tools/mui/tests/hires-portraits-off.sh BASE_WORKTREE    (the base worktree holds its own built ./exult)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
BASE=$(cd "${1:?base worktree}" && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/hires-portraits-off}
rm -rf "$OUT"
for who in base mine base2 mine2; do
	case $who in base*) E=$BASE ;; *) E=$ENGINE ;; esac
	RUN=$OUT/run-$who SHOTS=$OUT/$who EXULT_BIN=$E/exult sh "$ENGINE/tools/mui/tests/run.sh" "$HERE/hires-portraits-off.mui"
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
    best = min(diff(os.path.join(out, b, n), os.path.join(out, m, n)) for b in ("base", "base2") for m in ("mine", "mine2"))
    spread = diff(os.path.join(out, "base", n), os.path.join(out, "base2", n))
    print(f"{n}: best base/this match {best} differ (base runs differ by {spread})")
    ok = ok and best <= (0 if n.endswith(".excv") else max(NOISE, spread))
print("STOCK-UNCHANGED", "PASS" if ok and names else "FAIL")
sys.exit(0 if ok and names else 1)
PY
