#!/bin/bash
# mcmp.sh <refdir> <testdir>: per run, compare dump/manifest.txt (all file hashes). Prints counts and the differing runs.
R=$1 T=$2 same=0 diff=0 miss=0
for d in "$T"/*/; do
	n=$(basename "$d")
	[ -f "$d/dump/manifest.txt" ] || { echo "NODUMP $n"; miss=$((miss+1)); continue; }
	[ -f "$R/$n/dump/manifest.txt" ] || { echo "NOREF $n"; miss=$((miss+1)); continue; }
	if cmp -s <(grep -v -E '^(#|clock_ms|seed)' "$R/$n/dump/manifest.txt" | sort) <(grep -v -E '^(#|clock_ms|seed)' "$d/dump/manifest.txt" | sort); then
		same=$((same+1))
	else
		diff=$((diff+1)); echo "DIFF $n: $(diff <(sort "$R/$n/dump/manifest.txt") <(sort "$d/dump/manifest.txt") | grep '^>' | cut -f1 | tr -d '> ' | tr '\n' ' ')"
	fi
done
echo "RESULT $T vs $R: same=$same diff=$diff missing=$miss"
