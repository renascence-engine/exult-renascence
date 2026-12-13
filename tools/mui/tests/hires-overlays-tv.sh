#!/bin/sh
# Run hires/tv.mui (kept out of run.sh's default set: it needs this video block) with the UI layers on Auto (James's TV settings), headless, foreground.
#   tools/mui/tests/hires-overlays-tv.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
RUN=${RUN:-${TMPDIR:-/tmp}/hires-overlays-tv}
mkdir -p "$RUN"
cat >"$RUN/video.xml" <<'XML'
  <video>
    <ui>
      <universal>yes</universal>
      <width>0</width>
      <height>0</height>
      <scale_method>Point</scale_method>
      <fill_mode>Fit</fill_mode>
    </ui>
  </video>
XML
RUN=$RUN EXULT_TEST_VIDEO="$RUN/video.xml" sh "$HERE/run.sh" "$HERE/hires/tv.mui"
