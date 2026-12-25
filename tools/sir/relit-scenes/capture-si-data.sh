#!/bin/bash
# capture-si-data.sh: the Serpent Isle parity sets with both builds reading OUR data (MSYS2 bash on the PC).
#   capture-si-data.sh <exe> <outroot> <tag> <patchdir> [sets]
# sets (comma list, default all): si (phase 1, scenes-si.tsv), p2 (weather SI runs), p4 (air SI runs)
# The si set runs with -SeaOff (the p2 and p4 sets already do): the sea simulation is phase 3 and not ported, so
# without it uniform block 0 float 624 (sea_info.x) differs in every run at the base already (thresholds-v022-diag-seainfo.json).
# DATA=<folder> (environment) passes -DataPath and -NoCrc, for the reference only. Britannia Relit reads hd_lights.txt from its
# data folder, and shape_info.txt from the bundled exult_si.flx (a patch file can add rows but can't remove the stock 782
# light row), so DATA holds our hd_lights.txt and an exult_si.flx rebuilt (expack -i si/flx.in) with our si/shape_info.txt.
# <patchdir> holds data\hd_lights.txt and data\si\shape_info.txt (and shaded_light.txt) copied from the feature tree, so
# Britannia Relit's unmodified build (br022-shim) and ours read the same rows. Folders: <tag>-si-ourdata, <tag>-p2-si-ourdata,
# <tag>-p4-si-ourdata. Run the reference twice (two tags) for the noise floor. Same recipes as capture-sync022.sh.
set -u
cd "$(dirname "$0")"
EXE=$1 ROOT=$2 TAG=$3 PATCH=$4 SETS=${5:-si,p2,p4} DATA=${DATA:-}
export PATCH DATA
PS="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -SeaOff -Exe $EXE -PatchDir $PATCH ${DATA:+-DataPath $DATA -NoCrc}"
has() { case ",$SETS," in *",$1,"*) return 0;; esac; return 1; }
NT=hd_terrain=0,hd_seasons=no
if has si; then
	$PS -Out "$ROOT\\$TAG-si-ourdata" -Game si -Scenes all -Times default -Res 960x600 -Video $NT
	$PS -Out "$ROOT\\$TAG-si-ourdata" -Game si -Scenes all -Times 12:00,23:00 -Res 1920x1080 -Video $NT
fi
if has p2; then ./capture-weather.sh "$EXE" "$ROOT\\$TAG-p2-si-ourdata" all si; fi
if has p4; then SKIP=0 ./capture-air.sh "$EXE" "$ROOT\\$TAG-p4-si-ourdata" all si; fi
echo "capture-si-data done $TAG $(date +%s)"
