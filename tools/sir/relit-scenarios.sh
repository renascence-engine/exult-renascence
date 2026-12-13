#!/bin/zsh
# Relit tier scenarios: the option off is stock, and every way the GPU tier can be missing gives the CPU Shaded picture.
#
#   tools/sir/relit-scenarios.sh [-e EXULT] [-b BASE_EXULT] [-g BLACKGATE_PATH] [-k]
#
# Scenes: noon street at Trinsic (1040,2214), 960x600, shaded light with colour on, weather off. Cases:
#   off        relit/enabled no: no "RELIT:" line, and (with -b) the same picture as the base binary.
#   nogpu      option on, SDL's dummy video driver (no GPU device): "RELIT: fallback cpu (no GPU renderer".
#   scaler-no  option on, scaler_gpu no: the same fallback line, and the CPU picture.
#   pipeline   option on, EXULT_RELIT_FAIL=pipeline: "RELIT: fallback cpu", and the CPU picture.
#   threads1   option on, EXULT_SHADED_THREADS=1: the tier still draws ("route gpu") or falls back; no crash.
#   badlook    option on, a corrupt <PATCH>/relit_look.txt: "relit_look.txt: line N" is logged and the tier still draws.
#   toggle     the option flipped off and on 15 times a few frames apart (a Mui self-test script): no crash, a clean end.
# "The CPU picture" is the screen of the same paint with the option off: mean abs difference per channel <= 2.0 (townsfolk
# and speech move a little between runs). The windowed cases need the GPU renderer, so they open a window; the nogpu
# case is headless. Each run has its own throwaway folder, config, gamedat and saves; no user config or save is read or
# written. Exit 0 when every case passes. -k keeps the folder.
# RELIT_AUTOTEST_TIMEOUT (seconds, default 22) gives a slow build (TSan) longer before each run quits.
set -uo pipefail
HERE=${0:A:h}
WT=${HERE:h:h}
EXULT=$WT/exult
BASE=""
GAMEPATH=${BLACKGATE_PATH:-$HOME/Downloads/SERPENT107B/Ultima VII/Ultima VII - The Black Gate}
KEEP=0
while getopts "e:b:g:k" o; do
	case $o in
		e) EXULT=${OPTARG:A} ;;
		b) BASE=${OPTARG:A} ;;
		g) GAMEPATH=$OPTARG ;;
		k) KEEP=1 ;;
		*) exit 2 ;;
	esac
done
if [[ ! -x $EXULT || ! -d $GAMEPATH ]]; then
	echo "relit-scenarios: need an Exult binary ($EXULT) and Black Gate data ($GAMEPATH)" >&2
	exit 2
fi
RUN=$(mktemp -d -t relit-scenarios)
FAILED=0
pass() { echo "relit-scenarios: PASS $1"; }
fail() { echo "relit-scenarios: FAIL $1"; FAILED=1; }
# run_case NAME BINARY RELIT SCALER_GPU [badlook]; extra environment comes from the caller's env. Sets $DIR.
run_case() {
	local name=$1 bin=$2 relit=$3 scaler=$4 bad=${5:-} dir=$RUN/$1
	DIR=$dir
	mkdir -p $dir/gamedat $dir/saves $dir/dump $dir/mods/rt/data
	local modarg=()
	[[ $name == base ]] && modarg=(--nocrc)    # A base build from another tree has its own data checksum.
	if [[ -n $bad ]]; then
		print -r -- "sky 0.2 0.2" > $dir/mods/rt/data/relit_look.txt    # Too few numbers: the parser rejects the file.
		cat > $dir/mods/rt.cfg <<EOF
<mod_info><display_string>RELIT TEST</display_string><required_version>1.7.0git</required_version>
<patch>__MOD_PATH__/data</patch><gamedat_path>$dir/gamedat</gamedat_path><savegame_path>$dir/saves</savegame_path></mod_info>
EOF
		modarg+=(--mod rt)
	fi
	cat > $dir/exult.cfg <<EOF
<config>
  <disk><data_path>$WT/data</data_path>
    <game><blackgate><path>$GAMEPATH</path><mods>$dir/mods</mods><gamedat_path>$dir/gamedat</gamedat_path><savegame_path>$dir/saves</savegame_path></blackgate></game>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><cheat>yes</cheat></gameplay>
  <audio><enabled>no</enabled></audio>
  <video><game><width>960</width><height>600</height></game><display><width>960</width><height>600</height></display>
    <scale>1</scale><scale_method>Point</scale_method><fill_mode>Fit</fill_mode><vsync>0</vsync><scaler_gpu>$scaler</scaler_gpu>
    <relit><enabled>$relit</enabled></relit>
    <shaded_light><enabled>yes</enabled><colour>yes</colour><weather><enabled>no</enabled></weather></shaded_light>
  </video>
</config>
EOF
	local try
	for try in 1 2 3; do
		rm -f $dir/dump/*(N)
		EXULT_SHADED_HOUR=12 EXULT_SHADED_MINUTE=0 EXULT_SHADED_TELEPORT=1040,2214,0 EXULT_SHADED_DUMP=$dir/dump \
			EXULT_SHADED_DUMP_SCREEN=1 EXULT_SHADED_DUMP_AT=7000 SDL_AUDIO_DRIVER=dummy \
			"$bin" -c $dir/exult.cfg --game blackgate --nomenu $modarg --autotest 0x7ff --autotest-delay 3000 --autotest-timeout ${RELIT_AUTOTEST_TIMEOUT:-22} \
			> $dir/log.txt 2>&1 &
		local pid=$!
		( sleep $(( ${RELIT_AUTOTEST_TIMEOUT:-22} + 38 )); kill -9 $pid 2>/dev/null ) >/dev/null 2>&1 &
		local watch=$!
		wait $pid
		kill $watch 2>/dev/null
		# A loaded machine sometimes quits before the screen dump; try again (the headless case dumps no screen).
		[[ -f $dir/dump/shaded-0-screen.png || ( -n ${SDL_VIDEODRIVER:-} && -f $dir/dump/shaded-0-unlit.png ) ]] && break
	done
}
# Mean abs difference per channel of two screens; prints the largest of the three.
diff_screens() {
	python3 - "$1" "$2" <<'EOF'
import sys
import numpy as np
from PIL import Image
a = np.asarray(Image.open(sys.argv[1]).convert("RGB"), dtype=float)
b = np.asarray(Image.open(sys.argv[2]).convert("RGB"), dtype=float)
if a.shape != b.shape:
    print(999)
else:
    print(f"{np.abs(a - b).mean(axis=(0, 1)).max():.2f}")
EOF
}
same_picture() {    # CASE: its screen against the option-off control
	local ctrl=$RUN/off/dump/shaded-0-screen.png mine=$RUN/$1/dump/shaded-0-screen.png
	if [[ ! -f $ctrl || ! -f $mine ]]; then
		fail "$1: no screen dumped to compare"
		return
	fi
	local d=$(diff_screens $ctrl $mine)
	if [[ -z $d ]]; then
		fail "$1: picture compare did not run (python3 with numpy and Pillow needed)"
	elif (( d <= 2.0 )); then pass "$1: CPU picture (mean abs diff $d)"; else fail "$1: picture differs from the CPU picture (mean abs diff $d)"; fi
}
# off
run_case off $EXULT no yes
if grep -q "RELIT:" $DIR/log.txt; then fail "off: RELIT lines with the option off"; else pass "off: no RELIT lines"; fi
if [[ -n $BASE ]]; then
	run_case base $BASE no yes
	if [[ ! -f $RUN/base/dump/shaded-0-screen.png ]]; then
		echo "relit-scenarios: SKIP off vs base: the base binary dumped no screen (it needs the EXULT_SHADED_DUMP_SCREEN hook and the same data)"
	elif d=$(diff_screens $RUN/base/dump/shaded-0-screen.png $RUN/off/dump/shaded-0-screen.png) && (( d <= 2.0 )); then pass "off: same picture as the base binary (mean abs diff $d)"; else fail "off: differs from the base binary (${d:-?})"; fi
fi
# nogpu: the dummy video driver has no GPU device.
SDL_VIDEODRIVER=dummy run_case nogpu $EXULT yes yes
if grep -q "RELIT: fallback cpu (no GPU renderer" $DIR/log.txt; then pass "nogpu: fallback line"; else fail "nogpu: no fallback line ($(grep -m1 RELIT: $DIR/log.txt))"; fi
# scaler-no
run_case scaler-no $EXULT yes no
if grep -q "RELIT: fallback cpu" $DIR/log.txt; then pass "scaler-no: fallback line"; else fail "scaler-no: no fallback line"; fi
same_picture scaler-no
# pipeline failure
EXULT_RELIT_FAIL=pipeline run_case pipeline $EXULT yes yes
if grep -q "RELIT: fallback cpu" $DIR/log.txt; then pass "pipeline: fallback line"; else fail "pipeline: no fallback line"; fi
same_picture pipeline
# one light-pass thread
EXULT_SHADED_THREADS=1 run_case threads1 $EXULT yes yes
if grep -q "RELIT: route gpu\|RELIT: fallback cpu" $DIR/log.txt && [[ -f $DIR/dump/shaded-0-screen.png ]]; then
	pass "threads1: $(grep -m1 'RELIT: \(route\|fallback\)' $DIR/log.txt)"
else
	fail "threads1: no route line or no frame"
fi
# corrupt look file
run_case badlook $EXULT yes yes bad
if grep -q "relit_look.txt: line" $DIR/log.txt && grep -q "RELIT: route gpu" $DIR/log.txt; then
	pass "badlook: file ignored, tier draws"
else
	fail "badlook: expected 'relit_look.txt: line' and 'route gpu' ($(grep -m2 RELIT: $DIR/log.txt | tr '\n' ' '))"
fi
# toggle: the option flipped on and off every few frames, so the pipelines are destroyed while the worker may still be
# building them (run under ASan or TSan to check the worker's shutdown).
{
	print -r -- "# timeout: 30"
	print -r -- "wait 2500"
	for i in {1..15}; do
		print -r -- "set-config config/video/relit/enabled no"
		print -r -- "wait $(( (i % 4) * 7 + 1 ))"
		print -r -- "set-config config/video/relit/enabled yes"
		print -r -- "wait $(( (i % 3) * 11 + 1 ))"
	done
	print -r -- "wait 1500"
	print -r -- "quit"
} > $RUN/toggle.mui
EXULT_MUI_TEST=$RUN/toggle.mui EXULT_MUI_TEST_TIMEOUT=$(( ${RELIT_AUTOTEST_TIMEOUT:-22} + 18 )) run_case toggle $EXULT yes yes
if grep -q "MUI-TEST DONE .* 0 fail" $DIR/log.txt && grep -q "RELIT: \(ready\|route gpu\)" $DIR/log.txt; then
	pass "toggle: $(grep -c 'RELIT:' $DIR/log.txt) RELIT lines, no crash"
else
	fail "toggle: no clean finish ($(grep -m1 'MUI-TEST DONE' $DIR/log.txt))"
fi
echo "relit-scenarios: result $( (( FAILED )) && echo FAIL || echo PASS )"
if (( KEEP )); then echo "relit-scenarios: kept $RUN"; else rm -rf "$RUN"; fi
exit $FAILED
