#!/bin/bash
# sweep-skip0.sh: the phase 4 regression sweep with the air on (skippass 0), one build, on the PC (MSYS2 bash):
# the phase 2 weather scenes (capture-weather.sh, SKIP=0), the 14 phase 1 scenes and the SI set (960x600, their times,
# -Video hd_terrain=0,hd_seasons=no, sea off).   sweep-skip0.sh <exe> <out>
set -u
cd "$(dirname "$0")"
EXE=$1 OUT=$2
SKIP=0 ./capture-weather.sh $EXE $OUT/weather all both
PS="powershell.exe -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -SeaOff -SkipPass 0 -Exe $EXE"
$PS -Out $OUT/p1 -Scenes all -Times default -Res 960x600 -Video hd_terrain=0,hd_seasons=no
$PS -Out $OUT/si -Game si -Scenes all -Times default -Res 960x600 -Video hd_terrain=0,hd_seasons=no
echo "sweep-skip0 done $(date +%s)"
