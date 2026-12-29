#!/bin/sh
# Hi-res conversation faces (feature/hires-conversation-portraits): write a test face set into the throwaway mod's patch
# folder and run the scenarios, headless, foreground. Kept out of run.sh's default set (it needs the set in the mod).
#   tools/mui/tests/hires-portraits.sh
# hires-portraits.mui   : the set (shape 168 at scales 4 and 8, 170 at 4, 30 damaged) in all three styles
# hires-portraits-noset.mui : no file, then a file that is not a FLEX: every face from the game's art
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
RUN=${RUN:-${TMPDIR:-/tmp}/hires-portraits}
SHOTS=${SHOTS:-$RUN/shots}
export SHOTS
DATA=$RUN/mods/uic/data
mkdir -p "$DATA"
FAIL=0
rm -f "$DATA/hires_overlays.flx"
python3 "$HERE/hires/make_test_faces.py" "$DATA/hires_overlays.flx" 168:0:4 168:0:8 170:0:4 30:0:4:bad
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-portraits.mui" || FAIL=1
rm -f "$DATA/hires_overlays.flx"
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-portraits-noset.mui" || FAIL=1
printf 'this is not a flex file' > "$DATA/hires_overlays.flx"
RUN=$RUN sh "$HERE/run.sh" "$HERE/hires-portraits-noset.mui" || FAIL=1
rm -f "$DATA/hires_overlays.flx"
exit $FAIL
