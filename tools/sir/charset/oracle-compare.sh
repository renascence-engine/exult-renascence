#!/bin/sh
# Compare two oracle runs (oracle-run.sh output folders): exit 0 when every capture is byte-identical.
#   oracle-compare.sh BASE_OUT CANDIDATE_OUT
BASE=${1:?base folder}
CAND=${2:?candidate folder}
[ -f "$BASE/manifest.sha256" ] && [ -f "$CAND/manifest.sha256" ] || { echo "missing manifest"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
# Leave out the captures listed in unstable.txt (they differ between two runs of one binary; reasons are in the file).
TMP=$(mktemp -d "${TMPDIR:-/tmp}/oracle-compare.XXXXXX")
grep -v '^#' "$HERE/unstable.txt" | grep -v '^$' > "$TMP/names"
grep -v -F -f "$TMP/names" "$BASE/manifest.sha256" > "$TMP/base" || true
grep -v -F -f "$TMP/names" "$CAND/manifest.sha256" > "$TMP/cand" || true
RES=0
diff -u "$TMP/base" "$TMP/cand" || RES=1
N=$(wc -l < "$TMP/base" | tr -d ' ')
rm -rf "$TMP"
if [ $RES -eq 0 ]; then
	echo "oracle: $N captures byte-identical (unstable.txt captures left out)"
	exit 0
fi
echo "oracle: captures differ"
exit 1
