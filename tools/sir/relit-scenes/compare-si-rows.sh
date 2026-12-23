#!/bin/bash
# compare-si-rows.sh: our Serpent Isle capture against the reference that reads our data (MSYS2 bash on the PC).
#   compare-si-rows.sh <goldroot> <oursroot> <reportdir> [goldtag] [ourtag]
# Golden folders <goldtag>-{si,p2-si,p4-si}-ourdata (default v022), ours <ourtag>-... (default ours). Thresholds as for v0.2.1.
# Accepted game-logic differences (L3 only): Fawn bark text, Monitor's two ground items.
set -u
cd "$(dirname "$0")"
source /etc/profile 2>/dev/null
cd "$(dirname "$0")"
G=$1 O=$2 R=$3 GT=${4:-v022} OT=${5:-ours}
mkdir -p "$R"
run() {    # run <name> <golden> <ours> <thresholds> <phase>
	python3 relit_compare.py --ref "$G/$2" --test "$O/$3" --thresholds "$4" --phase "$5" --out "$R/$1.md" > /dev/null
	echo "$1 exit=$? $(sed -n 2p "$R/$1.md")"
}
run si "$GT-si-ourdata" "$OT-si-ourdata" thresholds-v021.json 1
run p2 "$GT-p2-si-ourdata" "$OT-p2-si-ourdata" thresholds-v021-p2.json 2
run p4 "$GT-p4-si-ourdata" "$OT-p4-si-ourdata" thresholds-v021-p4.json 4
echo "compare-si-rows done $(date +%s)"
