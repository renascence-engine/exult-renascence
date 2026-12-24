#!/bin/bash
# capture-weather.sh: run the phase 2 weather scene set (scenes-weather.tsv) with one build, on the PC (MSYS2 bash).
#   capture-weather.sh <exe> <out> [fixed|climate|all] [bg|si|both]
# Fixed scenes (wx-*, si-wx-*): the scene's times at 960x600, 12:00 and 23:00 at 1920x1080, hd_terrain=0,hd_seasons=no.
# Calendar scenes (wxc-*): 12:00 and 23:00 at 960x600 and 1920x1080, hd_terrain=0 (seasons on).
# (SKIP=0 in the environment turns the air on: the phase 4 sweep.)
# Every script gets 'sea off' first (-SeaOff), and the air is left out (-Phase weather: skippass 2).
set -u
cd "$(dirname "$0")"
EXE=$1 OUT=$2 SET=${3:-all} GAMES=${4:-both}
PS="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Phase weather -SeaOff ${SKIP:+-SkipPass $SKIP} -Exe $EXE -Out $OUT ${PATCH:+-PatchDir $PATCH} ${DATA:+-DataPath $DATA -NoCrc}"
names() {    # names <game> <set>
	awk -F'\t' -v g="$1" -v s="$2" '!/^#/ && NF > 8 && $7 == g && $9 == s { printf "%s%s", sep, $1; sep = "," }' scenes-weather.tsv
}
for g in bg si; do
	[ "$GAMES" = both ] || [ "$GAMES" = "$g" ] || continue
	if [ "$SET" = all ] || [ "$SET" = fixed ]; then
		sc=$(names $g fixed)
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times default -Res 960x600 -Video hd_terrain=0,hd_seasons=no
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times 12:00,23:00 -Res 1920x1080 -Video hd_terrain=0,hd_seasons=no
	fi
	if [ "$SET" = all ] || [ "$SET" = climate ]; then
		sc=$(names $g climate)
		[ -n "$sc" ] && $PS -Game $g -Scenes "$sc" -Times default -Res 960x600,1920x1080 -Video hd_terrain=0
	fi
done
echo "capture-weather done $(date +%s)"
