#!/bin/sh
# Run headless Mui_selftest scripts against a throwaway mod, foreground, one
# process per script. Needs Serpent Isle; its path is read from the user's
# exult.cfg (read only). Never installs and never writes to the user's saves.
#   tools/mui/tests/run.sh [script.mui ...]     (default: every *.mui here, then the screen matrix)
#   tools/mui/tests/run.sh --matrix             (only the screen matrix)
# The matrix (matrix/matrix.mui) runs once for each style (ultima, modern) and each Menu size
# (100, 150) on a second throwaway mod that also carries quests/mui/quests.txt, so the Quest
# Journal opens. Every screen gets expect-standard and a shot in $SHOTS/after/<style>-<size>-<screen>.png.
# Environment:
#   RUN    scratch folder (default $TMPDIR/ui-consistency-run)
#   SHOTS  folder for screenshots (default $RUN/shots), exported to scripts
#   EXULT_DATA  folder holding exult.flx (default $ENGINE/data; set for an out-of-tree build)
#   EXULT_BIN  engine binary (default ./exult of this worktree)
#   EXULT_USER_CFG  config to read the game path from
#   EXULT_TEST_VIDEO  file holding a <video> block to put into the throwaway config (to test a user's scaler and UI layers)
# Prints the MUI-TEST lines; each script must end "MUI-TEST DONE n pass 0 fail".
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
BIN=${EXULT_BIN:-$ENGINE/exult}
RUN=${RUN:-${TMPDIR:-/tmp}/ui-consistency-run}
SHOTS=${SHOTS:-$RUN/shots}
# Default config location: macOS keeps it under Library/Preferences, Linux in ~/.exult.cfg.
# On Linux point EXULT_USER_CFG at a scratch config (only its Serpent Isle path is read).
case $(uname -s) in
Darwin) CFG=${EXULT_USER_CFG:-$HOME/Library/Preferences/exult.cfg} ;;
*) CFG=${EXULT_USER_CFG:-$HOME/.exult.cfg} ;;
esac
# EXULT_DATA: the folder holding exult.flx (default: this checkout's data; set it for an out-of-tree build)
DATA=${EXULT_DATA:-$ENGINE/data}
GAMEPATH=$(sed -n '/<silverseed>/,/<\/silverseed>/s:.*<path>\(.*\)</path>.*:\1:p' "$CFG" | head -1)
mkdir -p "$RUN/mods/uic/data" "$RUN/mods/uicq/data" "$RUN/gamedat" "$RUN/saves" "$SHOTS/after" "$SHOTS/classic"
cp "$ENGINE/quests/mui/quests.txt" "$ENGINE/quests/mui/quest_hints.txt" "$RUN/mods/uicq/data/"
cp "$ENGINE/quests/mui/quest_places.txt" "$RUN/mods/uicq/data/"
# the codex scripts (codex.mui) read this one; the option is off until a script turns it on
cp "$HERE/codex/codex.txt" "$RUN/mods/uicq/data/"
# the smooth zoom script (smooth-zoom.mui) needs its regions in the uicq mod; off by default, so others see no change
cp "$HERE/smoothzoom/zoom_regions.txt" "$RUN/mods/uicq/data/"
# the environment foundation script (environment.mui) reads this one; the option is off until its run turns it on
cp "$HERE/environment/environment.txt" "$RUN/mods/uicq/data/"
for MODNAME in uic uicq; do
cat > "$RUN/mods/$MODNAME.cfg" <<MOD
<mod_info>
 <display_string>
UI CONSISTENCY TEST
 </display_string>
 <required_version>
  1.7.0git
 </required_version>
 <patch>
 __MOD_PATH__/data
 </patch>
 <gamedat_path>
 $RUN/gamedat
 </gamedat_path>
 <savegame_path>
 $RUN/saves
 </savegame_path>
</mod_info>
MOD
done
cat > "$RUN/exult.cfg" <<CONF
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
CONF
if [ -n "$EXULT_TEST_VIDEO" ]; then
	sed '$d' "$RUN/exult.cfg" > "$RUN/exult.cfg.new"
	cat "$EXULT_TEST_VIDEO" >> "$RUN/exult.cfg.new"
	echo "</config>" >> "$RUN/exult.cfg.new"
	mv "$RUN/exult.cfg.new" "$RUN/exult.cfg"
fi
MATRIX=0
if [ "$1" = "--matrix" ]; then
	MATRIX=1
	set --
elif [ $# -eq 0 ]; then
	MATRIX=2
	set --
	for f in "$HERE"/*.mui; do
		case "$f" in
		# the ttf scripts are screenshot scripts driven by ttf-run.sh (they need STYLE, W, H)
		*/ttf.mui | */ttf-classic.mui) ;;
		*/book-shots.mui) ;;
		# the environment scripts need the option on or off and their own config: environment-run.sh
		*/environment.mui | */environment-checks.mui) ;;
		# the roof map weather script needs the option on or off and its own config: roof-weather-run.sh
		*/roof-weather.mui) ;;
		# the controller scripts need a virtual pad and their own config: run-pad.sh (docs/controller.md)
		*/controller*.mui) ;;
		*) set -- "$@" "$f" ;;
		esac
	done
fi
FAILED=0
run_one() {	# script mod
	cp "$RUN/exult.cfg" "$RUN/exult.run.cfg"
	# gamedat keeps story flags and revealed hints from the last run and a new game does not clear them
	# (a second run of hints.mui in one RUN folder failed 35 checks): start every script from an empty one.
	rm -rf "$RUN/gamedat"
	mkdir -p "$RUN/gamedat"
	echo "== $1 ${STYLE:+($STYLE $SIZE)}"
	# A long script may say "# timeout: SECONDS" (the default is 120).
	LIMIT=$(sed -n 's/^# timeout: *\([0-9]*\).*/\1/p' "$1" | head -1)
	SHOTS=$SHOTS TESTS=$HERE SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy \
		EXULT_MUI_TEST="$1" EXULT_MUI_TEST_TIMEOUT=${EXULT_MUI_TEST_TIMEOUT:-${LIMIT:-120}} \
		"$BIN" -c "$RUN/exult.run.cfg" --game silverseed --mod "$2" --nomenu > "$RUN/log.txt" 2>&1
	RC=$?
	# A crash or sanitiser abort is a failure even when the script printed DONE.
	[ $RC -eq 0 ] || { echo "EXIT $RC (crash or abort): $1"; FAILED=1; }
	grep -E "MUI-TEST (PASS|FAIL|DONE)" "$RUN/log.txt" | tee "$RUN/last.txt" | grep -E "FAIL|DONE" || true
	grep -q "DONE [0-9]* pass 0 fail" "$RUN/last.txt" || FAILED=1
}
for script in "$@"; do
	# A script that needs the quest file (the Quest Journal) says "# mod: uicq".
	if grep -q '^# mod: uicq' "$script"; then
		run_one "$script" uicq
	else
		run_one "$script" uic
	fi
done
if [ $MATRIX -gt 0 ]; then
	for STYLE in ultima modern; do
		for SIZE in 100 150; do
			export STYLE SIZE
			run_one "$HERE/matrix/matrix.mui" uicq
		done
	done
fi
exit $FAILED
