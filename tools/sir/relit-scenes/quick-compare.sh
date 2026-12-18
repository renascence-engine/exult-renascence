#!/bin/bash
# quick-compare.sh: spot check on the PC (MSYS2 bash): run the same scenes with the reference and our shim build, compare.
#   quick-compare.sh <tag> <scenes,comma> <times,comma> <res> <phase: air|weather> [game: bg|si] [video keys]
# Output folders: C:/sir/relit-weather/runs/<tag>-ref, <tag>-ours; report <tag>.md (first lines and the failing items).
set -u
export MSYSTEM=CLANG64
EXTRA=${EXTRA:-} TAG=$1 SC=$2 TM=$3 RES=$4 PH=$5 GAME=${6:-bg} VID=${7:-hd_terrain=0,hd_seasons=no}
cd "$(dirname "$0")"
R=C:/sir/relit-weather/runs
for b in ref ours; do
	if [ $b = ref ]; then E=C:/sir/relit-ref/br021-shim/Exult.exe; else E=C:/sir/relit-weather/src/Exult.exe; fi
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Phase $PH -SeaOff -Exe $E -Out $R/$TAG-$b -Scenes "$SC" -Times "$TM" -Res "$RES" -Game $GAME -Video "$VID" $EXTRA -Force
done
source /etc/profile
cd "$(dirname "$0")"
python3 relit_compare.py --ref $R/$TAG-ref --test $R/$TAG-ours --thresholds ${TH:-$R/th-diag.json} --out $R/$TAG.md --phase 4 > /dev/null
sed -n 2,40p $R/$TAG.md | cut -c1-200
