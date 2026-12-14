#!/bin/sh
# Headless text-input ownership test: runs textinput*.mui in this folder with
# EXULT_TEXTINPUT_TRACE=1 against a throwaway mod. Foreground, never installs, never touches
# the user's saves or exult.cfg (only the Serpent Isle path is read from it).
#   tools/mui/tests/textinput-run.sh [script.mui ...]
# Environment: EXULT_DATA (folder with exult.flx), RUN (scratch folder), EXULT_BIN (engine, default ./exult), EXULT_USER_CFG.
# Each script must end "MUI-TEST DONE n pass 0 fail" and the trace must show every
# START matched by a STOP and no TAKEOVER, STRAY, LOST or UNPUMPED line.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
BIN=${EXULT_BIN:-$ENGINE/exult}
RUN=${RUN:-${TMPDIR:-/tmp}/textinput-run}
# Default config location: macOS keeps it under Library/Preferences, Linux in ~/.exult.cfg.
# On Linux point EXULT_USER_CFG at a scratch config (only its Serpent Isle path is read).
case $(uname -s) in
Darwin) CFG=${EXULT_USER_CFG:-$HOME/Library/Preferences/exult.cfg} ;;
*) CFG=${EXULT_USER_CFG:-$HOME/.exult.cfg} ;;
esac
# EXULT_DATA: the folder holding exult.flx (default: this checkout's data; set it for an out-of-tree build)
DATA=${EXULT_DATA:-$ENGINE/data}
GAMEPATH=$(sed -n '/<silverseed>/,/<\/silverseed>/s:.*<path>\(.*\)</path>.*:\1:p' "$CFG" | head -1)
mkdir -p "$RUN/mods/ti/data" "$RUN/gamedat" "$RUN/saves"
cat > "$RUN/mods/ti.cfg" <<MOD
<mod_info>
 <display_string>
TEXT INPUT TEST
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
[ $# -eq 0 ] && set -- "$HERE"/textinput*.mui
FAILED=0
for script in "$@"; do
	echo "== $script"
	cp "$RUN/exult.cfg" "$RUN/exult.run.cfg"
	SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy EXULT_TEXTINPUT_TRACE=1 \
		EXULT_MUI_TEST="$script" EXULT_MUI_TEST_TIMEOUT=${EXULT_MUI_TEST_TIMEOUT:-120} \
		"$BIN" -c "$RUN/exult.run.cfg" --game silverseed --mod ti --nomenu > "$RUN/log.txt" 2>&1 || true
	grep -E "MUI-TEST (FAIL|DONE)" "$RUN/log.txt" || true
	STARTS=$(grep -c "^TEXTINPUT START" "$RUN/log.txt" || true)
	STOPS=$(grep -c "^TEXTINPUT STOP" "$RUN/log.txt" || true)
	BAD=$(grep -cE "^TEXTINPUT (TAKEOVER|STRAY|LOST|UNPUMPED)" "$RUN/log.txt" || true)
	echo "TEXTINPUT trace: $STARTS start, $STOPS stop, $BAD rule breaks"
	grep -E "^TEXTINPUT (TAKEOVER|STRAY|LOST|UNPUMPED)" "$RUN/log.txt" || true
	grep -q "DONE [0-9]* pass 0 fail" "$RUN/log.txt" || FAILED=1
	[ "$STARTS" = "$STOPS" ] || FAILED=1
	[ "$BAD" = 0 ] || FAILED=1
	grep -qE "AddressSanitizer|runtime error:" "$RUN/log.txt" && FAILED=1
done
exit $FAILED
