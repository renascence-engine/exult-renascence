#!/bin/bash
# compare-sync022.sh: our capture against the 0.2.2 goldens, every set (MSYS2 bash on the PC).
#   compare-sync022.sh <goldroot> <oursroot> <reportdir>
# Goldens: v022t-noterrain, v022-walk-nowild, v022-p2, v022-p4, v022-si (Britannia Relit master c9e6bef, shim build).
# Thresholds as for v0.2.1 (the 0.2.2 reference is byte-identical to v0.2.1, so its noise floor is unchanged).
set -u
cd "$(dirname "$0")"
source /etc/profile 2>/dev/null
cd "$(dirname "$0")"
G=$1 O=$2 R=$3
mkdir -p "$R"
run() {    # run <name> <golden> <ours> <thresholds> <phase>
	python3 relit_compare.py --ref "$G/$2" --test "$O/$3" --thresholds "$4" --phase "$5" --out "$R/$1.md" > /dev/null
	echo "$1 exit=$? $(sed -n 2p "$R/$1.md")"
}
run noterrain v022t-noterrain ours-noterrain thresholds-v021.json 1
run walk v022-walk-nowild ours-walk-nowild thresholds-v021.json 1
run p2 v022-p2 ours-p2 thresholds-v021-p2.json 2
run p4 v022-p4 ours-p4 thresholds-v021-p4.json 4
run si v022-si ours-si thresholds-v021.json 1
echo "compare-sync022 done $(date +%s)"
