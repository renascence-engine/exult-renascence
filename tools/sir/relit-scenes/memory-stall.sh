#!/bin/zsh
# memory-stall.sh: one hidden Relit run, with the process's working set sampled twice a second (the relit-memory-stall
# regression test, and the repro for it). Same method as bench-5080.sh (one hidden game process on the PC through
# tools/pc/sir-pc, inline command only: no file is copied to the PC; results come back as text). Adds a `[mem]` line per sample:
# time, working set (MB), private bytes (MB). memory-stall-check.py reads the result: peak working set under a bound, and no
# frame over 500 ms.
# Usage: memory-stall.sh <out-dir> <scene> <WxH> <all|p1,...> [repeat] [wait_ms]
# Needs the bench lock (.agents/tasks/bench.lock on the Mac, C:\sir\bench\bench.lock on the PC) held by the caller.
# Environment: BENCH_EXE_DIR, BENCH_VIDEO, BENCH_ENV as in bench-5080.sh; MS_TAG (default run) names the output folder.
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
  wx-yew-snow 'tp 500 471 0;time 12 0;weather snow 600;snowcover 1;gale 0' wx-britain-rain 'tp 871 1413 0;time 12 0;weather rain 600;wetness 1'
  wx-river-ford 'tp 1096 1328 0;time 12 0;weather clear;wetness 1' wx-fens-swamp 'tp 1320 1128 0;time 12 0;weather rain 600;wetness 1'
  si-wx-monitor-snow 'tp 975 2551 0;time 12 0;weather snow 600;snowcover 1;gale 0'
  wx-britain-storm 'tp 871 1413 0;time 12 0;weather storm 600;wetness 1' air-snow-drops 'tp 500 471 0;time 12 0;weather blizzard 600;snowcover 1;gale 0.9'
  air-fens-fog 'tp 1320 1128 0;time 12 0;weather fog 600' si-air-monitor-snow 'tp 975 2551 0;time 12 0;weather snow 600;snowcover 1;gale 0')
# (Mode p4: the phase 4 frame, the air on (skippass 0) and the sea simulation off in both builds.)
# (Mode p2: the phase 2 weather frame, skippass 2 (air left out) and the sea simulation off in both builds.)
# (Scenes named si-* run Serpent Isle: places_si coordinates, the SI game folder and --game silverseed.)
walk=''; for i in $(seq ${WALKLOOPS:-3}); do walk+='walkto 1010 2218 0;wait 5000;walkto 1046 2218 0;wait 5000;'; done
for sc in ${(s:,:)SCENES}; do for r in ${(s:,:)RES}; do for m in ${(s:,:)MODES}; do for rep in $(seq $REPEAT); do
  run="${MS_TAG:-run}-$sc-$r-$m-r$rep"; [[ -f $OUT/$run.track ]] && { echo "$run exists"; continue; }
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
\$sj=Start-Job -ScriptBlock {param(\$f);1..500|%{\$q=Get-Process Exult -ErrorAction SilentlyContinue|Select-Object -First 1;if(\$q){('{0} {1} {2}' -f (Get-Date -Format HH:mm:ss.f),[int](\$q.WorkingSet64/1MB),[int](\$q.PrivateMemorySize64/1MB))|Add-Content \$f};Start-Sleep -Milliseconds 500}} -ArgumentList (\$d+'\\mem.txt')
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\\sir\\relit-harness\\tools\\sir\\relit-scenes\\run-hidden.ps1 -Direct -Tag run -OutDir \$d -Exe $EXED\\Exult.exe -ExeArgs "-c \`"\$d\\exult.cfg\`" --game $gk --nomenu" -WorkDir $EXED -TimeoutSec 400|Out-Null
"EXIT \$LASTEXITCODE";Stop-Job \$sj;Remove-Job \$sj -Force;if(Test-Path "\$d\\mem.txt"){Get-Content "\$d\\mem.txt"|%{"[mem] \$_"}};Get-Content "\$d\\run.out"|?{\$_ -like '[[]track]*' -or \$_ -like '[[]dirty*' -or \$_ -like '[[]stall]*' -or \$_ -like '[[]diag]*'};if(Select-String "\$d\\run.watch" -Pattern ' visible=1\$' -Quiet){'VISIBLE'}
PS
)
  enc=$(printf '%s' "$ps" | iconv -t UTF-16LE | base64 | tr -d '\n')
  echo "== $run ($(date +%T), ${#enc} enc chars)"
  perl -e 'alarm 480; exec @ARGV' ~/Desktop/SerpentIsle-Restoration/tools/pc/sir-pc "powershell -NoProfile -NonInteractive -EncodedCommand $enc" 2>/dev/null > "$OUT/$run.track"
  echo "   $(grep -c '^\[track\]' $OUT/$run.track) track lines, $(grep -m1 '^EXIT' $OUT/$run.track), $(grep -c VISIBLE $OUT/$run.track) visible"
done; done; done; done
