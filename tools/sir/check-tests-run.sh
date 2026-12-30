#!/usr/bin/env bash
# check-tests-run.sh: every test declared in the root Makefile.am check_PROGRAMS
# (= or +=) must be in the TESTS list that "make check" runs. Catches a later
# "check_PROGRAMS =" or "TESTS =" that resets the list (board row Q34).
# Run from a configured worktree: tools/sir/check-tests-run.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
declared=$(grep -E '^check_PROGRAMS[[:space:]]*\+?=' Makefile.am | sed -E 's/^[^=]*=//' | tr ' ' '\n' | grep -v '^$' | sort -u)
ran=$( { make -pn check 2>/dev/null || true; } | grep -E '^TESTS =' | tail -1 | sed -E 's/^[^=]*=//;s/\$\(EXEEXT\)//g' | tr ' ' '\n' | grep -v '^$' | sort -u)
missing=$(comm -23 <(echo "$declared") <(echo "$ran"))
echo "declared: $(echo "$declared" | wc -l | tr -d ' ')  run by make check: $(echo "$ran" | wc -l | tr -d ' ')"
if [ -n "$missing" ]; then echo "FAIL: declared but not run:"; echo "$missing" | sed 's/^/  /'; exit 1; fi
echo "PASS"
