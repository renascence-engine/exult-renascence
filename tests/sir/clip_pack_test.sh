#!/bin/zsh
# Voice clip pack headless scenario (feature/clip-pack, docs/voice_pack.md). Needs Serpent Isle and the SIR mod
# checkout (its tools/test/run-headless.sh; SIR_ROOT, default the folder that holds tools/exult-src) and a C++
# compiler with libvorbisenc. Never opens a window, never installs, never touches the user's saves or config.
# The pack is made here from generated sine tones (not speech) in a folder of this run's own, and removed by its
# exact path. Uses the fake read-aloud voice (a tone), so nothing is said.
#   tests/sir/clip_pack_test.sh [EXULT] [BASE_EXULT]   (DATA_DIR, BASE_DATA_DIR: the build trees' data folders, for out-of-tree builds)
# 1. Pack on, read-aloud on: pages with a clip play from the pack and are not read live; the page with no clip and
#    the page whose file is missing are read live; the speaker is looked up n, then f, then any.
# 2. Pack on, read-aloud off: the clips play, nothing else.
# 3. Stock unchanged: pack folder given but voice clips off, and no voice keys at all: no VOICE line, and the
#    read-aloud lines are the same as the base build's (BASE_EXULT, when given).
# 4. A pack with a wrong header is ignored.
# 5. Barks: gain and pan from the distance; too far, the Avatar, and a line with no clip are not played; barks off.
set -u
HERE=${0:A:h}
ENGINE=${HERE:h:h}
SIR_ROOT=${SIR_ROOT:-${ENGINE:h:h:h}}
EXULT=${1:-$ENGINE/exult}
BASE=${2:-}
OUT=${OUT:-${TMPDIR:-/tmp}/clip-pack-test-run}
# Only this run's own folder (named by this script) is cleared, by its exact path.
[[ $OUT == */clip-pack-test-run* ]] && rm -rf "$OUT"
mkdir -p "$OUT/bin"
fails=0
pass() { echo "CLIP-PACK-TEST PASS $1"; }
fail() { echo "CLIP-PACK-TEST FAIL $1 ($OUT)"; fails=$((fails + 1)); }
ln -s "${DATA_DIR:-$ENGINE/data}" "$OUT/bin/data"
cp "$HERE/clip_pack_exult.sh" "$OUT/bin/exult"
# The base build has its own data (its exult.flx has another checksum): BASE_DATA_DIR, default the same folder.
mkdir -p "$OUT/binbase"
ln -s "${BASE_DATA_DIR:-${DATA_DIR:-$ENGINE/data}}" "$OUT/binbase/data"
cp "$HERE/clip_pack_exult.sh" "$OUT/binbase/exult"
unset EXULT_SHADED_LIGHT EXULT_SHADED_COLOUR EXULT_SHADED_SUN EXULT_SHADED_WEATHER
# The pack: tones made by tone_pack.cxx, indexed by make_tone_pack.py.
INC=(); LIB=()
if command -v pkg-config > /dev/null && pkg-config --exists vorbisenc vorbis ogg; then
	INC=($(pkg-config --cflags vorbisenc vorbis ogg)); LIB=($(pkg-config --libs vorbisenc vorbis ogg))
elif [[ -d /opt/homebrew/include/vorbis ]]; then
	INC=(-I/opt/homebrew/include); LIB=(-L/opt/homebrew/lib -lvorbisenc -lvorbis -logg)
else
	LIB=(-lvorbisenc -lvorbis -logg)
fi
c++ -std=c++17 -O1 "${INC[@]}" "$HERE/tone_pack.cxx" "${LIB[@]}" -o "$OUT/tone_pack" > "$OUT/tone_build.log" 2>&1 \
	&& pass "tone tool built" || { fail "tone tool built (see $OUT/tone_build.log)"; echo "CLIP-PACK-TEST DONE $fails failed"; exit 1; }
python3 "$HERE/make_tone_pack.py" "$OUT/pack" "$OUT/tone_pack" && python3 "$HERE/make_tone_pack.py" "$OUT/badpack" "$OUT/tone_pack" --bad-header \
	&& pass "tone packs made" || { fail "tone packs made"; echo "CLIP-PACK-TEST DONE $fails failed"; exit 1; }
# run NAME EXULT AUDIO_XML GAMEPLAY_XML FUNCTION SECONDS: one headless run, log in $OUT/NAME.log.
run() {
	local name=$1 bin=$2 xml=$3 gameplay=$4 fn=$5 secs=$6 wrapper=$OUT/bin
	[[ $name == base ]] && wrapper=$OUT/binbase
	(
		export CLIP_PACK_REAL=$bin CLIP_PACK_XML=$xml EXULT_VOICE_LOG=1 EXULT_TTS_LOG=1 EXULT_TEST_GAMEPLAY_EXTRA=$gameplay EXULT_TEST_ADVANCE=fast
		cd "$SIR_ROOT" && tools/test/run-headless.sh -a -e "$wrapper/exult" -u "$HERE/clip_pack.uc" -t "$secs" "$fn"
	) > "$OUT/$name.log" 2>&1
}
MODERN='<menu_style>modern</menu_style>'
TTS='<tts><enabled>on</enabled><backend>fake</backend></tts>'
VOICE="<voice><enabled>yes</enabled><path>$OUT/pack</path></voice>"
count() { grep -c "$2" "$OUT/$1.log"; }
finished() { grep -q "HEADLESS: result PASS" "$OUT/$1.log"; }
# live NAME TEXT: read-aloud lines (kind=0, a page) with this text.
live() { grep -c "^TTS say .* kind=0 .*text=\".*$2" "$OUT/$1.log"; }
SPK='Clip page for the speaker.'; FACE='Clip page by face.'; ANY='Clip page for anyone.'; MISS='Clip row with a missing file.'; NONE='This page has no clip at all.'
# 1. Pack on, read-aloud on.
run both "$EXULT" "$VOICE$TTS" "$MODERN" 0x2101 60
finished both && pass "both: run finished" || fail "both: run finished"
(( $(count both '^VOICE pack folder=.*rows=7') == 1 )) && pass "both: the pack is read once" || fail "both: the pack is read once"
hits=$(grep '^VOICE hit kind=page' "$OUT/both.log" | sed -E 's/.*speaker=([^ ]+).*/\1/' | tr '\n' ' ')
[[ $hits == "n2 f2 - " ]] && pass "both: lookup order n, then f, then any ($hits)" || fail "both: lookup order ($hits)"
(( $(count both '^VOICE start page .*playing=yes') == 3 )) && pass "both: three clips started on the mixer" || fail "both: three clips started on the mixer"
for t in $SPK $FACE $ANY; do
	(( $(live both $t) == 0 )) && pass "both: clip page not read live: $t" || fail "both: clip page not read live: $t"
done
for t in $MISS $NONE; do
	(( $(live both $t) == 1 )) && pass "both: no clip, read live: $t" || fail "both: no clip, read live: $t"
done
(( $(count both '^VOICE missing file=') == 1 )) && pass "both: the missing file is logged once" || fail "both: the missing file is logged once"
# 2. Pack on, read-aloud off.
run voiceonly "$EXULT" "$VOICE" "$MODERN" 0x2101 60
finished voiceonly && pass "voiceonly: run finished" || fail "voiceonly: run finished"
(( $(count voiceonly '^VOICE start page .*playing=yes') == 3 )) && pass "voiceonly: three clips played with read-aloud off" || fail "voiceonly: three clips played"
(( $(count voiceonly '^TTS ') == 0 )) && pass "voiceonly: no read-aloud line" || fail "voiceonly: no read-aloud line"
# 3. Stock unchanged.
run offkey "$EXULT" "<voice><enabled>no</enabled><path>$OUT/pack</path></voice>$TTS" "$MODERN" 0x2101 60
run nokeys "$EXULT" "$TTS" "$MODERN" 0x2101 60
for n in offkey nokeys; do
	finished $n && pass "$n: run finished" || fail "$n: run finished"
	(( $(count $n '^VOICE ') == 0 )) && pass "$n: no VOICE line, no pack opened" || fail "$n: no VOICE line"
	(( $(live $n $SPK) + $(live $n $FACE) + $(live $n $ANY) + $(live $n $MISS) + $(live $n $NONE) == 5 )) && pass "$n: all five pages read live" || fail "$n: all five pages read live"
done
spoken() { grep '^TTS say ' "$OUT/$1.log" | sed -E 's/ gen=[0-9]+//' | sed -E 's/ t=[0-9]+$//'; }
[[ "$(spoken offkey)" == "$(spoken nokeys)" ]] && pass "keys at their defaults and voice off read the same lines" || fail "offkey and nokeys differ"
if [[ -n $BASE ]]; then
	run base "$BASE" "$TTS" "$MODERN" 0x2101 60
	finished base && pass "base: run finished" || fail "base: run finished"
	[[ "$(spoken base)" == "$(spoken nokeys)" ]] && pass "stock: the read-aloud lines are the base build's" || fail "stock: read-aloud lines differ from the base build"
fi
# 4. Wrong header.
run bad "$EXULT" "<voice><enabled>yes</enabled><path>$OUT/badpack</path></voice>$TTS" "$MODERN" 0x2101 60
(( $(count bad '^VOICE pack ignored') == 1 )) && pass "bad: the pack is ignored with one log line" || fail "bad: the pack is ignored with one log line"
(( $(count bad '^VOICE hit') == 0 )) && pass "bad: no clip played" || fail "bad: no clip played"
(( $(live bad $SPK) == 1 )) && pass "bad: read-aloud speaks the lines" || fail "bad: read-aloud speaks the lines"
# 5. Barks.
run barks "$EXULT" "$VOICE" '' 0x2100 40
finished barks && pass "barks: run finished" || fail "barks: run finished"
hit() { grep "^VOICE hit kind=bark .*speaker=$2 " "$OUT/$1.log"; }
l=$(hit barks n63); [[ $l == *"d=2.000"* && $l == *"dx=2"* ]] && pass "barks: a person near is played (d=2, dx=2)" || fail "barks: near ($l)"
l=$(hit barks -); [[ $l == *"d=6.000"* && $l == *"dx=6"* ]] && pass "barks: an any clip at 6 tiles" || fail "barks: any ($l)"
gains=$(grep '^VOICE start bark' "$OUT/barks.log" | sed -E 's/.*gain=([0-9.]+).*/\1/' | tr '\n' ' ')
[[ $gains == "1.000 0.666 " ]] && pass "barks: gain 1 at 2 tiles, 4/6 at 6 ($gains)" || fail "barks: gains ($gains)"
(( $(count barks '^VOICE start bark .*playing=yes') == 2 )) && pass "barks: two clips on the mixer" || fail "barks: two clips on the mixer"
(( $(count barks '^VOICE drop kind=bark why=far') == 1 )) && pass "barks: 20 tiles away is not played" || fail "barks: 20 tiles away"
(( $(count barks '^VOICE drop kind=bark why="not a numbered NPC"') == 1 )) && pass "barks: the Avatar is not played" || fail "barks: the Avatar"
(( $(count barks '^VOICE miss kind=bark') == 1 )) && pass "barks: a line with no clip is a miss (read live when read-aloud is on)" || fail "barks: miss"
run barksoff "$EXULT" "<voice><enabled>yes</enabled><barks>no</barks><path>$OUT/pack</path></voice>" '' 0x2100 40
(( $(count barksoff '^VOICE start bark') == 0 )) && pass "barks off: none played" || fail "barks off: none played"
# Clean up this run's own folder by its exact path.
[[ $OUT == */clip-pack-test-run* && -z ${KEEP:-} ]] && rm -rf "$OUT"
echo "CLIP-PACK-TEST DONE $fails failed"
exit $((fails > 0))
