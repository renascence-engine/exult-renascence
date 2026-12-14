#!/bin/zsh
# Test wrapper for tools/test/run-headless.sh -e: puts the voice and read-aloud settings into the run's own exult.cfg
# (the file after -c), then starts the real Exult. Used only by tests/sir/clip_pack_test.sh.
#   CLIP_PACK_REAL   the Exult binary to run
#   CLIP_PACK_XML    XML for inside <audio>, for example <voice><enabled>yes</enabled></voice>
args=("$@")
for ((i = 1; i <= $#args; i++)); do
	if [[ ${args[i]} == -c ]]; then
		cfg=${args[i+1]}
		if [[ -n ${CLIP_PACK_XML:-} ]]; then
			python3 - "$cfg" "$CLIP_PACK_XML" <<'PY'
import sys
p, extra = sys.argv[1:3]
s = open(p).read()
s = s.replace("<audio>", "<audio>" + extra, 1)
open(p, "w").write(s)
PY
		fi
	fi
done
exec "$CLIP_PACK_REAL" "$@"
