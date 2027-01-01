#!/bin/sh
# Full-body portraits in conversations (feature/full-body-conversation): write a test body set into the throwaway mod's
# patch folder and run the scenarios, headless, foreground. Kept out of run.sh's default set (it needs the set in the mod).
#   tools/mui/tests/hires-bodies.sh
# hires/bodies.mui : the set (shape 168 at scales 4 and 8, 170 at 4, 30 damaged) in Classic, Enhanced and Modern
# hires-bodies-noset.mui : no file, then a file that is not a FLEX, then a FLEX with only faces: every face stays
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
RUN=${RUN:-${TMPDIR:-/tmp}/hires-bodies}
SHOTS=${SHOTS:-$RUN/shots}
export SHOTS
DATA=$RUN/mods/uic/data
mkdir -p "$DATA"
FAIL=0
rm -f "$DATA/hires_bodies.flx"
python3 "$HERE/hires/make_test_faces.py" "$DATA/hires_bodies.flx" --bodies 168:0:4 168:0:8 170:0:4 30:0:4:bad
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires/bodies.mui" || FAIL=1
rm -f "$DATA/hires_bodies.flx"
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-bodies-noset.mui" || FAIL=1
printf 'this is not a flex file' > "$DATA/hires_bodies.flx"
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-bodies-noset.mui" || FAIL=1
python3 "$HERE/hires/make_test_faces.py" "$DATA/hires_bodies.flx" 168:0:4
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-bodies-noset.mui" || FAIL=1
rm -f "$DATA/hires_bodies.flx"
exit $FAIL
