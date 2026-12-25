#!/bin/sh
# Charset oracle runner: runs the capture scenes in tools/sir/charset/scenes headless, in the foreground, on a
# throwaway mod and config, writes screenshots and a manifest of their SHA-256 sums. Run it once with the
# base build and once with the candidate build, then compare with oracle-compare.sh: with no language pack and
# every option at its default the two manifests must be identical (engineering-policy rule 3, AC-1).
# Never installs, never touches the user's saves, config or James's game; the user's exult.cfg is read only
# for the game path. No window opens (SDL dummy video driver).
#   oracle-run.sh OUTDIR [STYLE...]       STYLE: classic ultima modern (default: all three)
# Environment:
#   EXULT_BIN       engine binary (required)
#   BUILD           folder holding data/exult.flx (default: the folder of EXULT_BIN)
#   GAME            silverseed (default) or blackgate
#   SIZES           "960x600" (default); e.g. "960x600 1146x480"
#   SCENES          scene names to run (default: all in scenes/)
#   FONTSET         config/gameplay/fonts for the run (default unset, i.e. original); original serif disabled
#   LANGUAGE        config/gameplay/language for the run (default unset)
#   EXULT_USER_CFG  config to read the game path from (default ~/Library/Preferences/exult.cfg)
# scenes.tsv maps each scene to its surfaces. Scenes the harness cannot drive yet (marked "none" there): the start menu, credits and intro, TTS,
# and the Classic cheat screen, journal and save gump (blocking screens with no script hook).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$(cd "$HERE/../../.." && pwd)
OUT=${1:?output folder}
shift
STYLES=${*:-"classic ultima modern"}
BIN=${EXULT_BIN:?set EXULT_BIN}
BUILD=${BUILD:-$(dirname "$BIN")}
GAME=${GAME:-silverseed}
SIZES=${SIZES:-"960x600"}
SCENES=${SCENES:-$(cd "$HERE/scenes" && ls *.mui | sed 's/\.mui$//')}
CFG=${EXULT_USER_CFG:-$HOME/Library/Preferences/exult.cfg}
GAMEPATH=$(sed -n "/<$GAME>/,/<\/$GAME>/s:.*<path>\(.*\)</path>.*:\1:p" "$CFG" | head -1)
[ -n "$GAMEPATH" ] || { echo "no <path> for $GAME in $CFG"; exit 2; }
RUN=$(mktemp -d "${TMPDIR:-/tmp}/charset-oracle.XXXXXX")
mkdir -p "$OUT" "$RUN/mods/uic/data" "$RUN/mods/uicq/data" "$RUN/gamedat" "$RUN/saves"
cp "$ENGINE/quests/mui/quests.txt" "$ENGINE/quests/mui/quest_hints.txt" "$ENGINE/quests/mui/quest_places.txt" "$RUN/mods/uicq/data/" 2>/dev/null || true
for MODNAME in uic uicq; do
cat > "$RUN/mods/$MODNAME.cfg" <<MOD
<mod_info>
 <display_string>
CHARSET ORACLE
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
LANGLINE=""
[ -n "$LANGUAGE" ] && LANGLINE="<language>$LANGUAGE</language>"
FONTLINE=""
[ -n "$FONTSET" ] && FONTLINE="<fonts>$FONTSET</fonts>"
cat > "$RUN/exult.cfg" <<CONF
<config>
  <disk>
    <data_path>$BUILD/data</data_path>
    <game>
      <$GAME>
        <path>$GAMEPATH</path>
        <mods>$RUN/mods</mods>
      </$GAME>
    </game>
  </disk>
  <gameplay>
    <skip_splash>yes</skip_splash>
    <cheat>yes</cheat>
    $LANGLINE
    $FONTLINE
  </gameplay>
  <audio>
    <enabled>no</enabled>
  </audio>
</config>
CONF
FAILED=0
for STYLE in $STYLES; do
	for SIZE in $SIZES; do
		W=${SIZE%x*}
		H=${SIZE#*x}
		for SCENE in $SCENES; do
			SCRIPT="$HERE/scenes/$SCENE.mui"
			[ -f "$SCRIPT" ] || { echo "no scene $SCENE"; FAILED=1; continue; }
			# A scene may say "# styles: ultima modern" when its window has no Classic equivalent the harness can drive.
			ONLY=$(sed -n 's/^# styles: *//p' "$SCRIPT" | head -1)
			if [ -n "$ONLY" ]; then case " $ONLY " in *" $STYLE "*) ;; *) continue ;; esac; fi
			TAG=$STYLE-$SIZE
			MOD=uic
			grep -q '^# mod: uicq' "$SCRIPT" && MOD=uicq
			LIMIT=$(sed -n 's/^# timeout: *\([0-9]*\).*/\1/p' "$SCRIPT" | head -1)
			TURN="key space"
			[ "$STYLE" = classic ] && TURN="game-click 160 100"
			rm -rf "$RUN/gamedat"
			mkdir -p "$RUN/gamedat"
			cp "$RUN/exult.cfg" "$RUN/exult.run.cfg"
			echo "== $SCENE $TAG"
			export STYLE W H TAG TURN SHOTS=$OUT
			set +e
			SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy EXULT_MUI_TEST="$SCRIPT" EXULT_MUI_TEST_TIMEOUT=${LIMIT:-90} \
				"$BIN" -c "$RUN/exult.run.cfg" --game "$GAME" --mod "$MOD" --nomenu > "$RUN/log-$SCENE-$TAG.txt" 2>&1 < /dev/null
			RC=$?
			set -e
			[ $RC -eq 0 ] || { echo "EXIT $RC: $SCENE $TAG"; FAILED=1; }
			grep -E "MUI-TEST (FAIL|DONE)" "$RUN/log-$SCENE-$TAG.txt" | tail -2
			grep -q "DONE [0-9]* pass 0 fail" "$RUN/log-$SCENE-$TAG.txt" || FAILED=1
			cp "$RUN/log-$SCENE-$TAG.txt" "$OUT/log-$SCENE-$TAG.txt"
		done
	done
done
# The manifest: one SHA-256 per capture, sorted by name (logs are not part of it).
(cd "$OUT" && ls *.png 2>/dev/null | sort | while read -r f; do shasum -a 256 "$f"; done > manifest.sha256)
echo "manifest: $OUT/manifest.sha256 ($(wc -l < "$OUT/manifest.sha256" | tr -d ' ') captures)"
# Remove only the scratch folder this run made, by its exact path.
rm -rf "$RUN"
exit $FAILED
