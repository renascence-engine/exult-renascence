#!/bin/sh
# Headless regression scenario: usecode that runs inside a conversation that is
# starting (an explosion's 0x626 call) must leave the conversation alone.
# Needs a Serpent Isle install (path read from exult.cfg, read only) and an exult
# built with the --h-nested test hook. Foreground, throwaway HOME and config.
#   tests/nested-usecode-conversation.sh [exult-binary]
# Passes when, with the explosion, Dupre's first line is not dropped and the choice
# shows the same number of answers and at least one face, as without the explosion.
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=${1:-$HERE/../exult}
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
CFG=${EXULT_USER_CFG:-$HOME/Library/Preferences/exult.cfg}
GAME=${SI_PATH:-$(sed -n '/<silverseed>/,/<\/silverseed>/s:.*<path>\(.*\)</path>.*:\1:p' "$CFG" | head -1)}
[ -n "$GAME" ] || { echo "no Serpent Isle path (set SI_PATH)"; exit 2; }
RUN=$(mktemp -d "${TMPDIR:-/tmp}/nested-uc.XXXXXX")
trap 'rm -rf "$RUN"' EXIT
mkdir -p "$RUN/home/Library/Application Support/Exult/silverseed/gamedat"
cat > "$RUN/exult.cfg" <<CFG
<config>
  <disk>
    <data_path>$(dirname "$BIN")/data</data_path>
    <game><silverseed><path>$GAME</path></silverseed></game>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><cheat>yes</cheat></gameplay>
  <audio><enabled>no</enabled></audio>
</config>
CFG
run() {    # run MODE -> log file $RUN/mode$1.log, sets rc
	HOME="$RUN/home" SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy H_TRACE=1 \
		"$BIN" -c "$RUN/exult.cfg" --game silverseed --nomenu --autotest-delay 6000 --autotest-timeout 20 \
		--h-nested "$1" --h-npc 1 > "$RUN/mode$1.log" 2>&1 &
	pid=$!
	( sleep 60; kill -9 $pid 2>/dev/null ) >/dev/null 2>&1 &
	w=$!
	wait $pid; rc=$?
	kill $w 2>/dev/null
}
fail=0
check() { if [ "$2" = ok ]; then echo "PASS $1"; else echo "FAIL $1"; fail=1; fi; }
run 2; rc2=$rc
run 1; rc1=$rc
run 3; rc3=$rc
a2=$(sed -n 's/.*choice answers \([0-9]*\) faces.*/\1/p' "$RUN/mode2.log" | head -1)
a1=$(sed -n 's/.*choice answers \([0-9]*\) faces.*/\1/p' "$RUN/mode1.log" | head -1)
f1=$(sed -n 's/.*choice answers [0-9]* faces \([0-9]*\).*/\1/p' "$RUN/mode1.log" | head -1)
echo "control: rc $rc2 answers $a2; with explosion: rc $rc1 answers $a1 faces $f1"
[ "$rc2" = 0 ] && grep -q "NESTED conversation returned" "$RUN/mode2.log" && r=ok || r=bad; check "control conversation completes" $r
[ "$rc1" = 0 ] && grep -q "NESTED conversation returned" "$RUN/mode1.log" && r=ok || r=bad; check "no crash, conversation completes" $r
grep -q "UCTRACE enter call_usecode 0x626\|NESTED object" "$RUN/mode1.log" && r=ok || r=bad; check "explosion scenario ran" $r
grep -q "text dropped" "$RUN/mode1.log" && r=bad || r=ok; check "first line not dropped" $r
[ -n "$a1" ] && [ "$a1" = "$a2" ] && r=ok || r=bad; check "same answers as control" $r
[ -n "$f1" ] && [ "$f1" -ge 1 ] && r=ok || r=bad; check "face still on screen at the choice" $r
# Mode 3: the conversation starts inside a sprite's own handler (issue #9: show_npc_message used to wait for
# that sprite forever; the run is killed after 60 s and has no "returned" line).
echo "sprite handler starts the conversation: rc $rc3"
[ "$rc3" = 0 ] && grep -q "NESTED conversation returned" "$RUN/mode3.log" && r=ok || r=bad; check "conversation inside a sprite handler does not hang" $r
grep -q "text dropped" "$RUN/mode3.log" && r=bad || r=ok; check "first line shown inside a sprite handler" $r
[ $fail = 0 ] || { echo "--- mode1 log tail"; tail -20 "$RUN/mode1.log"; echo "--- mode3 log tail"; tail -20 "$RUN/mode3.log"; }
exit $fail
