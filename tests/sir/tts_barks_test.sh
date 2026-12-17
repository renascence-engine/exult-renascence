#!/bin/zsh
# Spoken barks headless scenario (feature/tts-barks, docs/tts.md "Barks"). Needs Serpent Isle and the SIR mod
# checkout (its tools/test/run-headless.sh, SIR_ROOT, default the folder that holds tools/exult-src). Never opens a
# window, never installs, never touches the user's saves or config. Uses the fake voice (a tone), so nothing is said.
#   tests/sir/tts_barks_test.sh [EXULT]
# 1. Read aloud on, Speak barks on: a person close by is spoken (say kind=6); the Avatar's own text, an item label and
#    a person 20 tiles away are not; the same words twice are said once; three at once are said one at a time, the
#    nearer waiting one first.
# 2. Stock unchanged: Classic with Speak barks at its default (auto), and Read aloud off: no bark is spoken, and with
#    Read aloud off no TTS line at all.
# 3. A conversation line cuts a bark that is being said.
# 4. Animals (dog, cat, cow, pig, sheep, chicken, ox) are never spoken; a person next to them is.
set -u
HERE=${0:A:h}
ENGINE=${HERE:h:h}
SIR_ROOT=${SIR_ROOT:-${ENGINE:h:h:h}}
EXULT=${1:-$ENGINE/exult}
OUT=${OUT:-${TMPDIR:-/tmp}/tts-barks-test-run}
rm -rf "$OUT"
mkdir -p "$OUT"
fails=0
# The runner finds the data folder next to the binary it is given: a wrapper that adds the TTS settings goes in its
# own folder with the engine's data linked beside it.
mkdir -p "$OUT/bin"
ln -s "$ENGINE/data" "$OUT/bin/data"
cp "$HERE/tts_barks_exult.sh" "$OUT/bin/exult"
unset EXULT_SHADED_LIGHT EXULT_SHADED_COLOUR EXULT_SHADED_SUN EXULT_SHADED_WEATHER
# run NAME TTS_XML GAMEPLAY_XML FUNCTION SECONDS: one headless run, log in $OUT/NAME.log.
run() {
	local name=$1 tts=$2 gameplay=$3 fn=$4 secs=$5
	(
		export TTS_BARKS_REAL=$EXULT TTS_BARKS_TTS=$tts EXULT_TTS_LOG=1 EXULT_TEST_GAMEPLAY_EXTRA=$gameplay EXULT_TEST_ADVANCE=fast
		cd "$SIR_ROOT" && tools/test/run-headless.sh -a -e "$OUT/bin/exult" -u "$HERE/tts_barks.uc" -t "$secs" "$fn"
	) > "$OUT/$name.log" 2>&1
}
pass() { echo "TTS-BARKS-TEST PASS $1"; }
fail() { echo "TTS-BARKS-TEST FAIL $1 ($OUT)"; fails=$((fails + 1)); }
# said NAME TEXT: how many bark lines (kind=6) in the log have this text.
said() { grep -ci "^TTS say .* kind=6 .*text=\"$2" "$OUT/$1.log"; }
ON='<tts><enabled>on</enabled><backend>fake</backend><barks>on</barks></tts>'
# 1. Barks on.
run on "$ON" '' 0x2000 50
grep -q "HEADLESS: result PASS" "$OUT/on.log" && pass "on: run finished" || fail "on: run did not finish"
(( $(said on "Hail, friend") == 1 )) && pass "a person near is spoken" || fail "a person near is spoken"
for t in "Hmm, avatar" "Torch label" "Far away"; do
	(( $(said on "$t") == 0 )) && pass "not spoken: $t" || fail "not spoken: $t"
done
(( $(said on "Same words twice") == 1 )) && pass "same words twice: said once" || fail "same words twice: said once"
order=$(grep -i "^TTS say .* kind=6 " "$OUT/on.log" | python3 -c '
import re, sys
want = ["lead remark", "caladin is nearer", "marsten is further"]   # Caladin is spoken as "kaladin" (tts_pronounce.txt)
out = []
for l in sys.stdin:
    t = l.lower().replace("kaladin", "caladin")
    out += [w for w in want if re.search(r"text=\"" + w, t)]
print("|".join(out))')
[[ $order == "lead remark|caladin is nearer|marsten is further" ]] && pass "one at a time, nearest first ($order)" || fail "order: $order"
# Never two barks at once: each say after the first follows a start or a drop, never an unfinished one (a say replaces).
if python3 - "$OUT/on.log" <<'PY'
import re, sys
lines = [l for l in open(sys.argv[1]) if l.startswith("TTS ")]
gens, started = [], set()
for l in lines:
    m = re.match(r"TTS say gen=(\d+) kind=6", l)
    if m: gens.append(int(m.group(1)))
    m = re.match(r"TTS start gen=(\d+)", l)
    if m: started.add(int(m.group(1)))
# Every bark that was begun must have started (none cut by the next one).
sys.exit(0 if gens and all(g in started for g in gens) else 1)
PY
then pass "every bark said was heard to the start, none cut by another"; else fail "a bark was cut by another"; fi
# 2. Stock unchanged.
run classic '<tts><enabled>on</enabled><backend>fake</backend></tts>' '' 0x2000 50
(( $(grep -c "kind=6" "$OUT/classic.log") == 0 )) && pass "Classic, barks at default: none spoken" || fail "Classic, barks at default: none spoken"
run off '' '' 0x2000 50
(( $(grep -c "^TTS " "$OUT/off.log") == 0 )) && pass "Read aloud off: no TTS line" || fail "Read aloud off: no TTS line"
grep -q "HEADLESS: result PASS" "$OUT/off.log" && pass "off: run finished" || fail "off: run did not finish"
# 3. A conversation line cuts a bark that is being said: the bark is begun, then the conversation line is said, and the
# bark is never heard (no start of its generation after the conversation line), while the line itself starts.
run conv "$ON" '<menu_style>modern</menu_style>' 0x2001 40
if python3 - "$OUT/conv.log" <<'PY'
import re, sys
bark = None
conv_seen = conv_started = False
for l in open(sys.argv[1]):
    m = re.match(r"TTS say gen=(\d+) kind=6", l)
    if m and bark is None:
        bark = m.group(1)
    if re.match(r"TTS say gen=\d+ kind=0", l) and bark is not None:
        conv_seen = True
    if conv_seen and re.match(rf"TTS start gen={bark} ", l):
        sys.exit(1)    # the bark played over the conversation
    if conv_seen and re.match(r"TTS start gen=\d+ ", l):
        conv_started = True
sys.exit(0 if bark is not None and conv_seen and conv_started else 1)
PY
then pass "a conversation line cuts the bark and is itself spoken"; else fail "conversation vs bark (see $OUT/conv.log)"; fi
# 4. Animals do not speak their barks (fix/animal-barks): a dog and a cat close by are never spoken, a person is.
run animals "$ON" '' 0x2007 50
grep -q "HEADLESS: result PASS" "$OUT/animals.log" && pass "animals: run finished" || fail "animals: run did not finish"
for t in "Woof woof" "Meow meow" "Moo moo" "Oink oink" "Baa baa" "Cluck cluck" "Mooo mooo"; do
	(( $(said animals "$t") == 0 )) && pass "animal bark not spoken: $t" || fail "animal bark not spoken: $t"
done
(( $(said animals "Hail, human") == 1 )) && pass "a person's bark is still spoken" || fail "a person's bark is still spoken"
grep -q "bark drop reason=non-speaking" "$OUT/animals.log" && pass "animal barks dropped as non-speaking" || fail "animal barks dropped as non-speaking"
echo "TTS-BARKS-TEST DONE $fails failed"
exit $((fails > 0))
