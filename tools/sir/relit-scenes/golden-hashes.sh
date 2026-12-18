#!/bin/bash
# golden-hashes.sh: a golden tsv for one golden folder, on the PC (MSYS2 bash): one line per run with the SHA-256 of its
# manifest.txt, which lists every dump file's size and FNV-1a 64-bit hash (so the run's files are covered), and the run's
# dump file count.   golden-hashes.sh <golden folder, e.g. /c/sir/relit-ref/golden/v021-p4> <exe> > golden-v021-p4.tsv
set -u
D=$1 EXE=$2
n=$(basename "$D")
echo "# exe_sha256	$(sha256sum "$EXE" | cut -d' ' -f1)"
echo "# runs	$(ls "$D" | grep -c __)"
echo "# hash: SHA-256 over manifest.txt (name, file, bytes, width, height, format and FNV-1a 64 of every dump file)"
echo "# folder	run	dump_files	manifest_sha256"
for r in $(ls "$D" | grep __); do
	echo "$n	$r	$(ls "$D/$r/dump" | wc -l)	$(sha256sum "$D/$r/dump/manifest.txt" | cut -d' ' -f1)"
done
