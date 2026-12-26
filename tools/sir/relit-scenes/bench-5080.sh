#!/bin/zsh
# bench-5080.sh: frame-time bench of Britannia Relit's UNMODIFIED render path on the RTX 5080 (Phase 0, full-analysis.md 3.15 and 9b).
# One run = one hidden game process on the PC (tools/pc/sir-pc, inline command only: no file is copied to the PC). The raw `track` lines
# come back as text into $OUT/<run>.track, and bench_5080_stats.py makes the table. Their own per-frame timers (dev command `track`):
# logic, paint, lights (update_lighting) and present, in microseconds. The build is br-hidden: f2fdb21 with the one hidden-window line.
# Usage: bench-5080.sh <out-dir> <scene,...> <WxH,...> <all|p1,...> [repeat] [wait_ms]
# Needs the bench lock (.agents/tasks/bench.lock on the Mac, C:\sir\bench\bench.lock on the PC) held by the caller.
# Environment (to time another build the same way, e.g. the Relit port's shim build):
#   BENCH_EXE_DIR  folder with Exult.exe and data\ (default C:\sir\relit-ref\br-hidden)
#   BENCH_VIDEO    extra <video> keys, key=value,... (default none), e.g. hd_terrain=0,hd_seasons=no
#   BENCH_ENV      one extra environment variable for the game, NAME=value (diagnosis only, not for timing)
set -u
OUT=$1; SCENES=$2; RES=$3; MODES=$4; REPEAT=${5:-1}; WAITMS=${6:-30000}; WARM=120; FRAMES=600
here=${0:A:h}; mkdir -p "$OUT"; ob=${OUT:t}
EXED=${BENCH_EXE_DIR:-'C:\sir\relit-ref\br-hidden'}; EXEF=${EXED//\\//}
VXML=''; for kv in ${(s:,:)BENCH_VIDEO:-}; do VXML+="<${kv%%=*}>${kv#*=}</${kv%%=*}>"; done
typeset -A SETUP   # scene -> "tp;time;extra"
SETUP=(night-still 'tp 1046 2218 0;time 23 0;' day-street 'tp 1040 2214 0;time 12 0;' dusk 'tp 1040 2214 0;time 18 30;'
  fight-night 'tp 1040 2214 0;time 23 0;spawn 528 6' fight-day 'tp 1040 2214 0;time 12 0;spawn 528 6' bakery 'tp 884 1404 0;time 18 30;'
  cave-fire 'tp 653 1871 0;time 23 0;' castle-british 'tp 926 1135 0;time 23 0;' night-walk 'tp 1046 2218 0;time 23 0;WALK'
  si-monitor-night 'tp 975 2551 0;time 23 0;' si-fawn-night 'tp 1061 1881 0;time 23 0;' si-moonshade-night 'tp 2245 1858 0;time 23 0;'
  si-ice-plains-day 'tp 1503 928 0;time 12 0;'
  si-gwani-night 'tp 1160 838 0;time 23 0;' si-fawn-house-night 'tp 1019 1634 0;time 23 0;'
  wx-yew-snow 'tp 500 471 0;time 12 0;weather snow 600;snowcover 1;gale 0' wx-britain-rain 'tp 871 1413 0;time 12 0;weather rain 600;wetness 1'
  wx-river-ford 'tp 1096 1328 0;time 12 0;weather clear;wetness 1' wx-fens-swamp 'tp 1320 1128 0;time 12 0;weather rain 600;wetness 1'
  si-wx-monitor-snow 'tp 975 2551 0;time 12 0;weather snow 600;snowcover 1;gale 0'
  si-cave-mist 'tp 3004 1352 0;time 12 0;weather clear 600' si-bull-inn-rain 'tp 1292 2230 0;time 23 0;weather rain 600;wetness 1'
  wx-britain-storm 'tp 871 1413 0;time 12 0;weather storm 600;wetness 1' air-snow-drops 'tp 500 471 0;time 12 0;weather blizzard 600;snowcover 1;gale 0.9'
  air-fens-fog 'tp 1320 1128 0;time 12 0;weather fog 600' si-air-monitor-snow 'tp 975 2551 0;time 12 0;weather snow 600;snowcover 1;gale 0')
# (Mode p4: the phase 4 frame, the air on (skippass 0) and the sea simulation off in both builds.)
# (Mode p2: the phase 2 weather frame, skippass 2 (air left out) and the sea simulation off in both builds.)
# (Scenes named si-* run Serpent Isle: places_si coordinates, the SI game folder and --game silverseed.)
walk=''; for i in $(seq ${WALKLOOPS:-3}); do walk+='walkto 1010 2218 0;wait 5000;walkto 1046 2218 0;wait 5000;'; done
for sc in ${(s:,:)SCENES}; do for r in ${(s:,:)RES}; do for m in ${(s:,:)MODES}; do for rep in $(seq $REPEAT); do
  run="$sc-$r-$m-r$rep"; [[ -f $OUT/$run.track ]] && { echo "$run exists"; continue; }
  skip=0; sea=''; [[ $m == p1 ]] && skip=3; [[ $m == p2 ]] && { skip=2; sea='sea off;'; }; [[ $m == p4 ]] && { skip=0; sea='sea off;'; }
  s=${SETUP[$sc]}; a=${s%%;*}; rest=${s#*;}; b=${rest%%;*}; x=${rest#*;}
  body="wait $WAITMS"; [[ $x == WALK ]] && { body=${walk%;}; x=''; }
  cmds="${sea}god on;$a;$b;${x:+$x;}skippass $skip;wait 6000;track $((WARM+FRAMES));$body;quit"
  w=${r%x*}; h=${r#*x}
  gk=blackgate; gd='Ultima VII - The Black Gate'; wv=relitsfx.flx
  [[ $sc == si-* ]] && { gk=silverseed; gd='Ultima VII - Serpent Isle'; wv=sqsfxsi.flx; }
  ps=$(cat <<PS
\$ErrorActionPreference='Stop';\$env:PATH='C:\\msys64\\clang64\\bin;'+\$env:PATH
\$d='C:\\sir\\relit-ref\\timings\\$ob-$run';if(Test-Path \$d){throw 'exists'}
New-Item -ItemType Directory -Force "\$d\\gamedat","\$d\\saves"|Out-Null;\$g='D:/SteamLibrary/steamapps/common/Ultima VII/$gd'
\$c="<config><disk><data_path>$EXEF/data</data_path><game><$gk><path>\$g</path><gamedat_path>C:/sir/relit-ref/timings/$ob-$run/gamedat</gamedat_path><savegame_path>C:/sir/relit-ref/timings/$ob-$run/saves</savegame_path><waves>$wv</waves><keys>(default)</keys><autonotes>(default)</autonotes></$gk></game><save_compression_level>1</save_compression_level></disk><gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro><cheat>yes</cheat><smooth_walk>yes</smooth_walk><smooth_walk_everyone>no</smooth_walk_everyone><enhancements>yes</enhancements><bg_paperdolls>yes</bg_paperdolls><monster_respawn>7</monster_respawn></gameplay><audio><enabled>no</enabled></audio><video><game><width>$w</width><height>$h</height><border><red>0</red><green>0</green><blue>0</blue></border></game><scale>1</scale><vsync>0</vsync><hd_lighting>yes</hd_lighting><fullscreen>no</fullscreen><display><width>$w</width><height>$h</height></display><scale_method>Point</scale_method><fill_mode>Fit</fill_mode><fill_scaler>Point</fill_scaler><share_video_settings>yes</share_video_settings>$VXML</video></config>"
Set-Content -LiteralPath "\$d\\exult.cfg" -Value \$c -Encoding ASCII
\$env:SDL_VIDEODRIVER='windows';\$env:SDL_GPU_DRIVER='vulkan';\$env:EXULT_HIDDEN_WINDOW='1';\$env:EXULT_DEV_SCRIPT='$cmds'
Get-ChildItem Env:|?{\$_.Name -like 'EXULT_SHADED_*' -or \$_.Name -like 'EXULT_SHIM_*'}|%{Remove-Item "Env:\$(\$_.Name)"}
${BENCH_ENV:+\$env:${BENCH_ENV%%=*}='${BENCH_ENV#*=}'}
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\\sir\\relit-harness\\tools\\sir\\relit-scenes\\run-hidden.ps1 -Direct -Tag run -OutDir \$d -Exe $EXED\\Exult.exe -ExeArgs "-c \`"\$d\\exult.cfg\`" --game $gk --nomenu" -WorkDir $EXED -TimeoutSec 400|Out-Null
"EXIT \$LASTEXITCODE";Get-Content "\$d\\run.out"|?{\$_ -like '[[]track]*' -or \$_ -like '[[]dirty*'};if(Select-String "\$d\\run.watch" -Pattern ' visible=1\$' -Quiet){'VISIBLE'}
PS
)
  enc=$(printf '%s' "$ps" | iconv -t UTF-16LE | base64 | tr -d '\n')
  echo "== $run ($(date +%T), ${#enc} enc chars)"
  perl -e 'alarm 480; exec @ARGV' ~/Desktop/SerpentIsle-Restoration/tools/pc/sir-pc "powershell -NoProfile -NonInteractive -EncodedCommand $enc" 2>/dev/null > "$OUT/$run.track"
  echo "   $(grep -c '^\[track\]' $OUT/$run.track) track lines, $(grep -m1 '^EXIT' $OUT/$run.track), $(grep -c VISIBLE $OUT/$run.track) visible"
done; done; done; done
