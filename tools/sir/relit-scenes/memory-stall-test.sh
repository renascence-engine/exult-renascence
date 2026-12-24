#!/bin/zsh
# memory-stall-test.sh: the relit-memory-stall regression test. One hidden Relit run (night-still, 1440p, 600 measured
# frames after 120 warm-up) on the PC, then memory-stall-check.py: peak working set under 3 GB, no frame over 500 ms.
# Needs the bench lock (Mac and PC) held by the caller. Before the fix (batch 27) it fails: about 20 GB and 2-3 s frames.
# Usage: memory-stall-test.sh <out-dir> [WxH]    (BENCH_EXE_DIR as in bench-5080.sh; default Britannia Relit's build)
set -u
here=${0:A:h}; out=$1; res=${2:-2560x1440}
export BENCH_VIDEO=${BENCH_VIDEO:-hd_terrain=0,hd_seasons=no}
MS_TAG=${MS_TAG:-mst} $here/memory-stall.sh $out night-still $res p4 1 30000 || exit 2
python3 $here/memory-stall-check.py $out/${MS_TAG:-mst}-night-still-$res-p4-r1.track
