#!/bin/bash
# capture-air.sh: run the phase 4 air scene set (scenes-air.tsv) with one build, on the PC (MSYS2 bash).
#   capture-air.sh <exe> <out> [fixed|walk|climate|all] [bg|si|both]
# Fixed scenes: the scene's times at 960x600, 12:00 and 23:00 at 1920x1080, hd_terrain=0,hd_seasons=no.
# Climate scenes (air-leaves): 12:00 and 18:30 at 960x600 and 12:00 at 1920x1080, hd_terrain=0 (seasons on).
# Every script gets 'sea off' first (-SeaOff: the sea simulation is phase 3), and the air is on (-Phase air: skippass 0).
set -u
cd "$(dirname "$0")"
EXE=$1 OUT=$2 SET=${3:-all} GAMES=${4:-both}
PS="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Phase air -SeaOff -Exe $EXE -Out $OUT"
names() {    # names <game> <set>
	awk -F'\t' -v g="$1" -v s="$2" '!/^#/ && NF > 8 && $7 == g && $9 == s { printf "%s%s", sep, $1; sep = "," }' scenes-air.tsv
}
for g in bg si; do
	[ "$GAMES" = both ] || [ "$GAMES" = "$g" ] || continue
	if [ "$SET" = all ] || [ "$SET" = fixed ]; then
		sc=$(names $g fixed)
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times default -Res 960x600 -Video hd_terrain=0,hd_seasons=no
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times 12:00,23:00 -Res 1920x1080 -Video hd_terrain=0,hd_seasons=no
	fi
	if [ "$SET" = all ] || [ "$SET" = walk ]; then
		# Scenes where the Avatar walks: smooth_walk off (the smoothing is each build's own).
		sc=$(names $g walk)
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times default -Res 960x600 -Video hd_terrain=0,hd_seasons=no -NoSmoothWalk
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times 12:00,18:30 -Res 1920x1080 -Video hd_terrain=0,hd_seasons=no -NoSmoothWalk
	fi
	if [ "$SET" = all ] || [ "$SET" = climate ]; then
		sc=$(names $g climate)
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times default -Res 960x600 -Video hd_terrain=0
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times 12:00 -Res 1920x1080 -Video hd_terrain=0
	fi
done
echo "capture-air done $(date +%s)"
