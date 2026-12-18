#!/bin/bash
# golden-hashes.sh: the golden tsv for one golden folder, on the PC (MSYS2 bash): every dump file's size and SHA-256.
#   golden-hashes.sh <golden folder, e.g. /c/sir/relit-ref/golden/v021-p4> <exe> > golden-v021-p4.tsv
set -u
D=$1 EXE=$2
n=$(basename "$D")
echo "# exe_sha256	$(sha256sum "$EXE" | cut -d' ' -f1)"
echo "# runs	$(ls "$D" | grep -c __)	dump_files	$(ls "$D"/*/dump/* | wc -l)"
echo "# hash: SHA-256 over the file's bytes"
echo "# folder	run	file	bytes	hash"
for r in $(ls "$D" | grep __); do
	for f in "$D/$r"/dump/*; do
		echo "$n	$r	$(basename "$f")	$(stat -c %s "$f")	$(sha256sum "$f" | cut -d' ' -f1)"
	done
done
