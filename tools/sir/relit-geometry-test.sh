#!/bin/zsh
# Relit tier geometry test: the lit picture keeps every edge of the unlit frame where it was (no warped paths).
#
#   tools/sir/relit-geometry-test.sh [-e EXULT] [-g BLACKGATE_PATH] [-k] [-r WxH ...]
#
# For each resolution (default 960x600 1146x480 1720x720) and scene (noon street, 23:00 street at Trinsic,
# 1040,2214) Exult runs once with the Relit tier on and once with it off (the CPU Shaded path, the control), with
# display = game size at scale 1, so the screen holds the game's own pixels. The recorder's unlit frame and the
# screen of the same paint are dumped (EXULT_SHADED_DUMP, EXULT_SHADED_DUMP_SCREEN) and compared by
# tools/sir/relit-parity.py --geometry --strict, after its --self-test (a 2 px bend and a 2 px shift must fail).
# Exit 0 when every pair passes.
#
# The Relit tier needs the SDL GPU renderer, so this run opens a window (SDL's dummy driver has no GPU device and
# would only test the fallback). A GPU run that falls back to the CPU fails the test. Everything is in a
# throwaway folder with its own config, gamedat and saves; no user config or save is read or written. -k keeps it.
set -uo pipefail
HERE=${0:A:h}
WT=${HERE:h:h}
EXULT=$WT/exult
GAMEPATH=${BLACKGATE_PATH:-$HOME/Downloads/SERPENT107B/Ultima VII/Ultima VII - The Black Gate}
KEEP=0
RESOLUTIONS=()
while getopts "e:g:kr:" o; do
	case $o in
		e) EXULT=${OPTARG:A} ;;
		g) GAMEPATH=$OPTARG ;;
		k) KEEP=1 ;;
		r) RESOLUTIONS+=($OPTARG) ;;
		*) exit 2 ;;
	esac
done
(( ${#RESOLUTIONS} )) || RESOLUTIONS=(960x600 1146x480 1720x720)
if [[ ! -x $EXULT || ! -d $GAMEPATH ]]; then
	echo "relit-geometry: need an Exult binary ($EXULT) and Black Gate data ($GAMEPATH)" >&2
	exit 2
fi
RUN=$(mktemp -d -t relit-geometry)
PAIRS=$RUN/pairs
mkdir -p $PAIRS
finish() {
	if (( KEEP )); then echo "relit-geometry: kept $RUN"; else rm -rf "$RUN"; fi
}
FAILED=0
# One run: mode (gpu|cpu), scene, resolution. Writes $PAIRS/<mode>-<scene>-<res>-{unlit,lit}.png.
capture() {
	local mode=$1 scene=$2 res=$3 dir=$RUN/$1-$2-$3 hour=12 relit=no
	[[ $scene == night ]] && hour=23
	[[ $mode == gpu ]] && relit=yes
	local w=${res%x*} h=${res#*x}
	mkdir -p $dir/gamedat $dir/saves $dir/dump
	cat > $dir/exult.cfg <<EOF
<config>
  <disk><data_path>$WT/data</data_path>
    <game><blackgate><path>$GAMEPATH</path><gamedat_path>$dir/gamedat</gamedat_path><savegame_path>$dir/saves</savegame_path></blackgate></game>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><cheat>yes</cheat></gameplay>
  <audio><enabled>no</enabled></audio>
  <video><game><width>$w</width><height>$h</height></game><display><width>$w</width><height>$h</height></display>
    <scale>1</scale><scale_method>Point</scale_method><fill_mode>Fit</fill_mode><vsync>0</vsync><scaler_gpu>yes</scaler_gpu>
    <relit><enabled>$relit</enabled></relit>
    <shaded_light><enabled>yes</enabled><colour>yes</colour><weather><enabled>no</enabled></weather></shaded_light>
  </video>
</config>
EOF
	local try
	for try in 1 2 3; do
		rm -f $dir/dump/*(N)
		EXULT_SHADED_HOUR=$hour EXULT_SHADED_MINUTE=0 EXULT_SHADED_TELEPORT=1040,2214,0 EXULT_SHADED_DUMP=$dir/dump \
			EXULT_SHADED_DUMP_SCREEN=1 EXULT_SHADED_DUMP_AT=7000 SDL_AUDIO_DRIVER=dummy \
			"$EXULT" -c $dir/exult.cfg --game blackgate --nomenu --autotest 0x7ff --autotest-delay 3000 --autotest-timeout 22 \
			> $dir/log.txt 2>&1 &
		local pid=$!
		( sleep 60; kill -9 $pid 2>/dev/null ) >/dev/null 2>&1 &
		local watch=$!
		wait $pid
		kill $watch 2>/dev/null
		[[ -f $dir/dump/shaded-0-screen.png && -f $dir/dump/shaded-0-unlit.png ]] && break
	done
	if [[ ! -f $dir/dump/shaded-0-screen.png ]]; then
		echo "relit-geometry: FAIL $mode $scene $res: no frame dumped (log $dir/log.txt)"
		FAILED=1
		return
	fi
	if [[ $mode == gpu ]] && ! grep -q "RELIT: route gpu" $dir/log.txt; then
		echo "relit-geometry: FAIL $mode $scene $res: the Relit tier did not draw ($(grep -m1 'RELIT:' $dir/log.txt))"
		FAILED=1
		return
	fi
	cp $dir/dump/shaded-0-unlit.png $PAIRS/$mode-$scene-$res-unlit.png
	cp $dir/dump/shaded-0-screen.png $PAIRS/$mode-$scene-$res-lit.png
}
for res in $RESOLUTIONS; do
	for scene in day night; do
		capture gpu $scene $res
		capture cpu $scene $res
	done
done
# The check itself first: it must catch a 2 px bend and a shift on one of our own unlit frames.
SELF=$(print -l $PAIRS/*-unlit.png(N) | head -1)
if [[ -n $SELF ]]; then
	python3 $HERE/relit-parity.py --self-test $SELF || FAILED=1
fi
python3 $HERE/relit-parity.py --no-look --geometry $PAIRS --strict || FAILED=1
echo "relit-geometry: result $( (( FAILED )) && echo FAIL || echo PASS )"
finish
exit $FAILED
