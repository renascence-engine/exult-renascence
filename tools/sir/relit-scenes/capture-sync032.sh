#!/bin/bash
# capture-sync032.sh: the Relit 0.3.2 sync capture: one build, every parity set, on the PC (MSYS2 bash).
#   capture-sync032.sh <exe> <outroot> <tag> [sets]
# sets (comma list, default all): noterrain, walk, p2, p4, si, n032 (the scenes 0.3.x added: cave mist, inn in rain, CRT)
# Folders: <outroot>\<tag>-noterrain (208 runs), <tag>-walk-nowild (16), <tag>-p2 (133), <tag>-p4 (95), <tag>-si (55), <tag>-n032 (10).
# The same recipes as the v021 goldens (see README.md and capture-weather.sh / capture-air.sh).
set -u
cd "$(dirname "$0")"
EXE=$1 ROOT=$2 TAG=$3 SETS=${4:-noterrain,walk,p2,p4,si,n032}
PS="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Exe $EXE"
has() { case ",$SETS," in *",$1,"*) return 0;; esac; return 1; }
NT=hd_terrain=0,hd_seasons=no
if has noterrain; then
	sc=$(awk -F'\t' '!/^#/ && NF > 3 && $1 != "trinsic-night-walk" { printf "%s%s", sep, $1; sep = "," }' scenes.tsv)
	$PS -Out "$ROOT\\$TAG-noterrain" -Scenes "$sc" -Times all -Res 960x600,1146x480,1920x1080,2560x1440 -Video $NT
fi
if has walk; then
	$PS -Out "$ROOT\\$TAG-walk-nowild" -Scenes trinsic-night-walk -Times all -Res 960x600,1146x480,1920x1080,2560x1440 -Video $NT,hd_quality=custom,hd_effects/wildlife=no
fi
if has p2; then ./capture-weather.sh "$EXE" "$ROOT\\$TAG-p2" all both; fi
if has p4; then SKIP=0 ./capture-air.sh "$EXE" "$ROOT\\$TAG-p4" all both; fi
if has si; then
	$PS -Out "$ROOT\\$TAG-si" -Game si -Scenes all -Times default -Res 960x600 -Video $NT
	$PS -Out "$ROOT\\$TAG-si" -Game si -Scenes all -Times 12:00,23:00 -Res 1920x1080 -Video $NT
fi
if has n032; then
	PA="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Phase air -SeaOff -Game si -Exe $EXE"
	$PA -Out "$ROOT\\$TAG-n032" -Scenes si-air-cave-mist,si-air-bull-inn-rain -Times default -Res 960x600,1920x1080 -Video $NT
	$PA -Out "$ROOT\\$TAG-n032" -Scenes si-air-crt-ui -Times default -Res 960x600,1920x1080 -Video $NT,hd_crt=tv,hd_crt_ui=yes
fi
echo "capture-sync032 done $TAG $(date +%s)"
