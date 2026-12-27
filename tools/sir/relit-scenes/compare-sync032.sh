#!/bin/bash
# compare-sync032.sh: our capture against the 0.3.2 goldens, every set (MSYS2 bash on the PC).
#   compare-sync032.sh <goldroot> <oursroot> <reportdir>
# Goldens: v032-noterrain, v032-walk-nowild, v032-p2, v032-p4, v032-si, v032-n032 (Britannia Relit v0.3.2, shim build).
# Thresholds as for v0.2.2 (float 624, sea_info.x, is the known accepted difference: thresholds-v022-diag-seainfo.json
# is used for phase 1 so the sea simulation we have not ported does not hide anything else).
# Also: refref <goldroot> <v022root> <reportdir> compares the 0.3.2 goldens with the 0.2.2 goldens run by run (manifest-compare.sh).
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
run noterrain v032-noterrain ours-noterrain thresholds-v022-diag-seainfo.json 1
run walk v032-walk-nowild ours-walk-nowild thresholds-v022-diag-seainfo.json 1
run p2 v032-p2 ours-p2 thresholds-v021-p2.json 2
run p4 v032-p4 ours-p4 thresholds-v021-p4.json 4
run si v032-si ours-si thresholds-v021.json 1
run n032 v032-n032 ours-n032 thresholds-v021-p4.json 4
echo "compare-sync032 done $(date +%s)"
