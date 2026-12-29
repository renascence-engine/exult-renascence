#!/bin/sh
# Before and after captures for the hi-res conversation faces, headless (SDL dummy driver). Needs Pillow and the portrait
# pictures (read only, never copied into the repo): PORTRAITS is the folder holding 157-hurd.jpg and 158-ivor.jpg.
#   tools/mui/tests/hires/shots.sh [OUTDIR]     (default ~/Desktop/SIR/hires-portraits)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TESTS=$(dirname "$HERE")
PORTRAITS=${PORTRAITS:-$HOME/Desktop/SIR-portraits/hires-ours}
OUT=${1:-$HOME/Desktop/SIR/hires-portraits}
RUN=${RUN:-${TMPDIR:-/tmp}/hires-portraits-shots}
mkdir -p "$RUN/mods/uic/data" "$OUT"
python3 "$HERE/make_test_faces.py" "$RUN/mods/uic/data/hires_overlays.flx" --from-image \
	"168:0:8:67:75:$PORTRAITS/157-hurd.jpg" "170:0:8:67:75:$PORTRAITS/158-ivor.jpg"
RUN=$RUN SHOTS=$OUT sh "$TESTS/run.sh" "$HERE/shots.mui"
rm -f "$RUN/mods/uic/data/hires_overlays.flx"
