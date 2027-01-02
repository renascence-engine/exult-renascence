#!/bin/sh
# Headless scenario for --autotest-npc and --autotest-event (fork only; not part of the upstream PR).
#   SIR_ROOT=<Serpent Isle Restored checkout> tools/test/autotest_options.sh
# Runs Exult headless in a throwaway folder, in a new game of the SIR mod compiled with tools/test/autotest_probe.uc
# (function 0x1FBE prints the item and event it was called with (the Avatar is item -356, NPC n is item -n)), and checks:
#   no options       -> item -356 (NPC 0, the Avatar), event 1 (double click)
#   --autotest-npc 1 -> item -1 (NPC 1; hex 0x1 accepted too)
#   --autotest-event -> passed through (decimal and hex)
#   bad NPC number, missing NPC, bad event number -> exit status 1, no function run
# Needs Serpent Isle (path read from the user's exult.cfg, read only), the built SIR mod sources and ucc. Without
# them it exits 77 (skipped), so `make check` passes on a machine without the game.
# Environment: EXULT (binary, default ./exult of this tree), UCC, SIR_ROOT, EXULT_USER_CFG, RUN (scratch folder).
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
EXULT=${EXULT:-$TOP/exult}
UCC=${UCC:-$TOP/tools/compiler/ucc}
case $(uname -s) in
Darwin) CFG=${EXULT_USER_CFG:-$HOME/Library/Preferences/exult.cfg} ;;
*) CFG=${EXULT_USER_CFG:-$HOME/.exult.cfg} ;;
esac
skip() {
	echo "SKIP: $1"
	exit 77
}
[ -n "$SIR_ROOT" ] || skip "SIR_ROOT not set"
SRC=$SIR_ROOT/mod/serpent_restored/src
MODDATA=$SIR_ROOT/mod/serpent_restored/data
[ -x "$EXULT" ] || skip "no exult binary at $EXULT"
[ -x "$UCC" ] || skip "no ucc at $UCC"
[ -f "$SRC/usecode.uc" ] && [ -d "$MODDATA" ] || skip "no SIR mod build under $SIR_ROOT"
[ -f "$CFG" ] || skip "no exult.cfg at $CFG"
GAMEPATH=$(sed -n '/<silverseed>/,/<\/silverseed>/s:.*<path>\(.*\)</path>.*:\1:p' "$CFG" | head -1)
[ -d "$GAMEPATH" ] || skip "no Serpent Isle path in $CFG"
DATA=$TOP/data
[ -f "$DATA/exult.flx" ] || skip "no exult.flx in $DATA (build the tree first)"

RUN=${RUN:-${TMPDIR:-/tmp}/autotest-options-run}
rm -rf "$RUN/mods" "$RUN/gamedat" "$RUN/saves"
mkdir -p "$RUN/mods/sir_test/data" "$RUN/gamedat" "$RUN/saves"
for f in "$MODDATA"/*; do
	[ "$(basename "$f")" = usecode ] || ln -s "$f" "$RUN/mods/sir_test/data/"
done
printf '#include "usecode.uc"\n#include "%s"\n' "$HERE/autotest_probe.uc" >"$RUN/tests.uc"
UCINC="-I $SRC/local -I $SRC -I $SRC/stub"
[ -d "$SRC/local" ] || UCINC="-I $SRC -I $SRC/stub"
if ! (cd "$SRC" && "$UCC" $UCINC -o "$RUN/mods/sir_test/data/usecode" "$RUN/tests.uc" >"$RUN/ucc.log" 2>&1); then
	cat "$RUN/ucc.log"
	echo "FAIL: probe usecode did not compile"
	exit 1
fi
cat >"$RUN/mods/sir_test.cfg" <<EOF
<mod_info>
 <display_string>
SIR TEST
 </display_string>
 <required_version>
  1.7.0git
 </required_version>
 <patch>
 $RUN/mods/sir_test/data
 </patch>
 <gamedat_path>
 $RUN/gamedat
 </gamedat_path>
 <savegame_path>
 $RUN/saves
 </savegame_path>
</mod_info>
EOF
cat >"$RUN/exult.cfg" <<EOF
<config>
  <disk>
    <data_path>$DATA</data_path>
    <game>
      <silverseed>
        <path>$GAMEPATH</path>
        <mods>$RUN/mods</mods>
      </silverseed>
    </game>
  </disk>
  <gameplay>
    <skip_splash>yes</skip_splash>
    <cheat>yes</cheat>
  </gameplay>
  <audio>
    <enabled>no</enabled>
  </audio>
</config>
EOF

FAILS=0
# run NAME EXPECTED_STATUS EXPECTED_PATTERN [exult args]: the function is 0x1FBE; the run quits 6 s after the call.
run() {
	name=$1
	want=$2
	pattern=$3
	shift 3
	log=$RUN/$name.log
	SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy "$EXULT" -c "$RUN/exult.cfg" --game silverseed --mod sir_test \
		--nomenu --autotest 0x1FBE --autotest-delay 3000 --autotest-timeout 8 "$@" >"$log" 2>&1 &
	pid=$!
	(
		sleep 90
		kill -9 $pid 2>/dev/null
	) >/dev/null 2>&1 &
	watch=$!
	wait $pid
	status=$?
	kill $watch 2>/dev/null
	wait $watch 2>/dev/null
	# A modal scene can make the autotest watchdog end the run with 124 after a normal pass.
	[ "$want" = 0 ] && [ "$status" = 124 ] && status=0
	if [ "$status" = "$want" ] && grep -q -- "$pattern" "$log"; then
		echo "TEST PASS $name"
	else
		echo "TEST FAIL $name (exit $status, wanted $want; pattern '$pattern')"
		FAILS=$((FAILS + 1))
	fi
}
run default 0 'PROBE item=-356 event=1$'
run npc1 0 'PROBE item=-1 event=1$' --autotest-npc 1
run npc_hex 0 'PROBE item=-1 event=1$' --autotest-npc 0x1
run event9 0 'PROBE item=-356 event=9$' --autotest-event 9
run npc_event 0 'PROBE item=-1 event=9$' --autotest-npc 1 --autotest-event 0x9
run bad_npc 1 'bad NPC number' --autotest-npc abc
run missing_npc 1 'does not exist' --autotest-npc 99999
run bad_event 1 'bad event number' --autotest-event 15
for n in bad_npc missing_npc bad_event; do
	if grep -q PROBE "$RUN/$n.log"; then
		echo "TEST FAIL $n: the function ran"
		FAILS=$((FAILS + 1))
	fi
done
[ "$FAILS" = 0 ] && echo "AUTOTEST-OPTIONS: all passed" && exit 0
echo "AUTOTEST-OPTIONS: $FAILS failed"
exit 1
